import { test } from 'node:test';
import assert from 'node:assert/strict';
import { BetaRegistry } from '../../tools/beta-service/worker.mjs';

function service() {
  const values = new Map();
  const store = {
    get: async k => structuredClone(values.get(k)),
    put: async (k, v) => { values.set(k, structuredClone(v)); },
    delete: async k => values.delete(k),
    list: async ({ prefix }) => new Map([...values].filter(([k]) => k.startsWith(prefix))),
    setAlarm: async () => {}
  };
  let queue = Promise.resolve();
  const registry = new BetaRegistry({ storage: store,
    blockConcurrencyWhile: f => { const next = queue.then(f); queue = next.catch(() => {}); return next; }
  }, { ADMIN_TOKEN: 'private-admin', CODE_SECRET: 'private-code-salt' });
  return async (path, method = 'GET', body, token, ip = '127.0.0.1') => {
    const headers = { 'cf-connecting-ip': ip };
    if (token) headers.authorization = 'Bearer ' + token;
    return registry.fetch(new Request('https://test.invalid' + path, {
      method, headers, ...(body === undefined ? {} : { body: JSON.stringify(body) })
    }));
  };
}
const device = 'aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa';
const create = async (api, extra = {}) => (await api('/admin/campaigns', 'POST', { name: '持续修复', ...extra }, 'private-admin')).json();
const envelope = (build, channel = 'beta') => ({ schema: 2,
  payload: btoa(JSON.stringify({ channel, build })), signature: 'test-only-signature' });

test('同一内测资格可接收完整包和单程序更新', async () => {
  const api = service();
  const campaign = await create(api);
  const joined = await (await api('/join', 'POST', { code: campaign.code, device })).json();
  for (const [index, binary] of [false, true].entries()) {
    const payload = { schema: binary ? 3 : 2, channel: 'beta', build: '2026110200010' + index,
      binaryOnly: binary, releases: [{ platforms: { windows: {
        installMode: binary ? 'replace' : 'package',
        ...(binary ? { artifactType: 'windows-program' } : {})
      } } }] };
    const signed = { schema: 2, payload: btoa(JSON.stringify(payload)), signature: 'test-only-signature' };
    assert.equal((await api(`/admin/campaigns/${campaign.id}/manifest`, 'PUT', signed, 'private-admin')).status, 200);
    const received = await (await api('/manifest', 'GET', undefined, joined.token)).json();
    assert.deepEqual(JSON.parse(atob(received.payload)), payload);
  }
});

test('同一内测码支持多次构建，未经验证无法检测，关闭后资格失效', async () => {
  const api = service();
  assert.equal((await api('/admin/campaigns', 'POST', {})).status, 401);
  const c = await create(api);
  assert.match(c.code, /^[0-9]{8}$/);
  assert.equal((await api('/manifest')).status, 401);
  const joined = await (await api('/join', 'POST', { code: c.code, device })).json();
  assert.match(joined.token, /^[a-f0-9]{64}$/);
  assert.equal((await api('/manifest', 'GET', undefined, joined.token)).status, 404);
  for (const build of ['20261102000001', '20261102000002']) {
    assert.equal((await api(`/admin/campaigns/${c.id}/manifest`, 'PUT', envelope(build), 'private-admin')).status, 200);
    assert.equal((await api(`/admin/campaigns/${c.id}/manifest`, 'PUT', envelope(build), 'private-admin')).status, 200);
    const result = await api('/manifest', 'GET', undefined, joined.token);
    assert.equal(result.status, 200);
    assert.equal(result.headers.get('cache-control'), 'no-store');
    assert.equal((await result.json()).payload, envelope(build).payload);
  }
  assert.equal((await api(`/admin/campaigns/${c.id}/manifest`, 'PUT', envelope('20261102000001'), 'private-admin')).status, 409);
  assert.equal((await api(`/admin/campaigns/${c.id}/manifest`, 'PUT', envelope('20261102000003', 'stable'), 'private-admin')).status, 400);
  await api(`/admin/campaigns/${c.id}`, 'PATCH', { active: false }, 'private-admin');
  assert.equal((await api('/manifest', 'GET', undefined, joined.token)).status, 403);
  assert.equal((await api('/join', 'POST', { code: c.code, device })).status, 403);
});

test('名额限制串行执行，同设备重验证不重复扣名额，旧令牌撤销', async () => {
  const api = service();
  const c = await create(api, { maxUses: 1 });
  const first = await (await api('/join', 'POST', { code: c.code, device })).json();
  const again = await (await api('/join', 'POST', { code: c.code, device })).json();
  assert.notEqual(first.token, again.token);
  assert.equal((await api('/manifest', 'GET', undefined, first.token)).status, 403);
  assert.equal((await api('/join', 'POST', { code: c.code, device: 'bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb' })).status, 403);
  const states = await (await api('/admin/campaigns', 'GET', undefined, 'private-admin')).json();
  assert.equal(states[0].uses, 1);
});

test('过期及连续猜码受限，可延期，无明文内测码管理列表', async () => {
  const api = service();
  const c = await create(api, { expiresAt: '2020-01-01T00:00:00Z' });
  for (let i = 0; i < 5; i++) assert.equal((await api('/join', 'POST', { code: c.code, device })).status, 403);
  assert.equal((await api('/join', 'POST', { code: c.code, device })).status, 429);
  await api(`/admin/campaigns/${c.id}`, 'PATCH', { expiresAt: null }, 'private-admin');
  assert.equal((await api('/join', 'POST', { code: c.code, device }, undefined, '127.0.0.2')).status, 200);
  const states = await (await api('/admin/campaigns', 'GET', undefined, 'private-admin')).json();
  assert.equal('code' in states[0], false);
  assert.equal((await api('/join', 'POST', null)).status, 400);
});


test('同轮次补发码保留旧码与既有会话，权限及关闭状态仍受限制', async () => {
  const api=service(); const c=await create(api);
  const first=await (await api('/join','POST',{code:c.code,device})).json();
  await api(`/admin/campaigns/${c.id}/manifest`,'PUT',envelope('20261108000001'),'private-admin');
  assert.equal((await api(`/admin/campaigns/${c.id}/invite`,'POST',{})).status,401);
  const issued=await (await api(`/admin/campaigns/${c.id}/invite`,'POST',{},'private-admin')).json();
  assert.equal(issued.id,c.id);assert.match(issued.code,/^[0-9]{8}$/);assert.notEqual(issued.code,c.code);
  assert.equal((await api('/manifest','GET',undefined,first.token)).status,200);
  const next=await (await api('/join','POST',{code:issued.code,device:'bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb'})).json();
  assert.equal((await api('/manifest','GET',undefined,next.token)).status,200);
  assert.equal((await api('/join','POST',{code:c.code,device:'cccccccc-cccc-cccc-cccc-cccccccccccc'})).status,200);
  await api(`/admin/campaigns/${c.id}`,'PATCH',{active:false},'private-admin');
  assert.equal((await api(`/admin/campaigns/${c.id}/invite`,'POST',{},'private-admin')).status,403);
  assert.equal((await api('/manifest','GET',undefined,next.token)).status,403);
});
