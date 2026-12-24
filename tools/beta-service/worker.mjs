// 内测资格服务：代码与令牌只保存在私有 Durable Object，公开更新入口不受影响。
const json = (body, status = 200) => new Response(JSON.stringify(body), {
  status, headers: { 'content-type': 'application/json; charset=utf-8', 'cache-control': 'no-store' }
});
const hex = bytes => [...new Uint8Array(bytes)].map(x => x.toString(16).padStart(2, '0')).join('');
const random = () => hex(crypto.getRandomValues(new Uint8Array(32)));
export async function digest(value) {
  return hex(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(value)));
}
export class BetaRegistry {
  constructor(ctx, env) { this.ctx = ctx; this.env = env; }
  fetch(request) { return this.ctx.blockConcurrencyWhile(() => this.route(request)); }
  async codeKey(code) {
    const key = await crypto.subtle.importKey('raw', new TextEncoder().encode(this.env.CODE_SECRET),
      { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
    return 'code/' + hex(await crypto.subtle.sign('HMAC', key, new TextEncoder().encode(code)));
  }
  async issueCode(id) {
    let code, key;
    do {
      let value;
      do { value = crypto.getRandomValues(new Uint32Array(1))[0]; } while (value >= 4200000000);
      code = String(value % 100000000).padStart(8, '0');
      key = await this.codeKey(code);
    } while (await this.ctx.storage.get(key));
    await this.ctx.storage.put(key, id);
    return code;
  }
  active(c) { return c && c.active && (!c.expiresAt || Date.parse(c.expiresAt) > Date.now()); }
  async route(request) {
    if (!this.env.ADMIN_TOKEN || !this.env.CODE_SECRET) return json({ error: 'service_unavailable' }, 503);
    const store = this.ctx.storage;
    const path = new URL(request.url).pathname;
    const auth = request.headers.get('authorization') || '';
    const admin = path.startsWith('/admin/');
    if (admin && auth !== 'Bearer ' + this.env.ADMIN_TOKEN) return json({ error: 'unauthorized' }, 401);
    if (request.method !== 'GET' && Number(request.headers.get('content-length') || 0) > 131072)
      return json({ error: 'too_large' }, 413);
    let body = {};
    if (['POST', 'PATCH', 'PUT'].includes(request.method)) {
      const text = await request.text();
      if (text.length > 131072) return json({ error: 'too_large' }, 413);
      try { body = JSON.parse(text); } catch { return json({ error: 'bad_request' }, 400); }
      if (!body || typeof body !== 'object' || Array.isArray(body)) return json({ error: 'bad_request' }, 400);
    }
    if (admin) {
      if (path === '/admin/campaigns' && request.method === 'POST') {
        if (typeof body.name !== 'string' || !body.name.trim() || body.name.length > 100
            || (body.expiresAt && !Number.isFinite(Date.parse(body.expiresAt)))
            || (body.maxUses != null && (!Number.isInteger(body.maxUses) || body.maxUses < 1)))
          return json({ error: 'bad_campaign' }, 400);
        const campaign = { id: crypto.randomUUID(), name: body.name.trim(), active: true,
          expiresAt: body.expiresAt || null, maxUses: body.maxUses || null, uses: 0,
          createdAt: new Date().toISOString() };
        await store.put('campaign/' + campaign.id, campaign);
        const code = await this.issueCode(campaign.id);
        return json({ ...campaign, code });
      }
      if (path === '/admin/campaigns' && request.method === 'GET')
        return json([...(await store.list({ prefix: 'campaign/' })).values()].map(c => ({ ...c, manifest: undefined })));
      const match = path.match(/^\/admin\/campaigns\/([a-f0-9-]{36})(\/(?:manifest|invite))?$/);
      if (!match) return json({ error: 'not_found' }, 404);
      const key = 'campaign/' + match[1];
      const campaign = await store.get(key);
      if (!campaign) return json({ error: 'not_found' }, 404);
      if (match[2] === '/invite') {
        if (request.method !== 'POST') return json({ error: 'method_not_allowed' }, 405);
        if (!this.active(campaign)) return json({ error: 'inactive' }, 403);
        const code = await this.issueCode(campaign.id);
        return json({ ...campaign, manifest: undefined, code });
      }
      if (match[2]) {
        if (request.method === 'GET') return campaign.manifest
          ? new Response(campaign.manifest, { headers: { 'content-type': 'application/json', 'cache-control': 'no-store' } })
          : json({ error: 'no_build' }, 404);
        if (request.method === 'PUT') {
          if (typeof body.payload !== 'string' || typeof body.signature !== 'string') return json({ error: 'bad_manifest' }, 400);
          let payload;
          try { payload = JSON.parse(atob(body.payload)); } catch { return json({ error: 'bad_manifest' }, 400); }
          if (payload.channel !== 'beta' || !/^[0-9]{10,14}$/.test(payload.build || '')) return json({ error: 'wrong_channel' }, 400);
          if (campaign.build === payload.build && campaign.manifest === JSON.stringify(body))
            return json({ build: payload.build, unchanged: true });
          if (campaign.build && BigInt(payload.build) <= BigInt(campaign.build)) return json({ error: 'build_not_newer' }, 409);
          campaign.manifest = JSON.stringify(body);
          campaign.build = payload.build;
          await store.put(key, campaign);
          return json({ build: payload.build });
        }
      } else if (request.method === 'PATCH') {
        if ('expiresAt' in body && body.expiresAt !== null && !Number.isFinite(Date.parse(body.expiresAt)))
          return json({ error: 'bad_expiry' }, 400);
        if ('maxUses' in body && body.maxUses !== null && (!Number.isInteger(body.maxUses) || body.maxUses < campaign.uses))
          return json({ error: 'bad_limit' }, 400);
        for (const field of ['expiresAt', 'maxUses']) if (field in body) campaign[field] = body[field];
        if ('active' in body) campaign.active = !!body.active;
        await store.put(key, campaign);
        return json({ ...campaign, manifest: undefined });
      }
      return json({ error: 'method_not_allowed' }, 405);
    }
    if (path === '/join' && request.method === 'POST') {
      const ip = request.headers.get('cf-connecting-ip') || 'unknown';
      const rateKey = 'rate/' + await digest(this.env.CODE_SECRET + ip);
      let rate = await store.get(rateKey);
      const now = Date.now();
      if (!rate || now - rate.start > 600000) rate = { start: now, count: 0 };
      if (rate.count >= 5) return json({ error: 'rate_limited' }, 429);
      const valid = /^[0-9]{8}$/.test(body.code || '') && /^[a-f0-9-]{36}$/.test(body.device || '');
      const id = valid ? await store.get(await this.codeKey(body.code)) : null;
      const campaign = id ? await store.get('campaign/' + id) : null;
      const deviceKey = id ? 'device/' + id + '/' + await digest(body.device) : '';
      const previous = deviceKey ? await store.get(deviceKey) : null;
      if (!campaign || !this.active(campaign) || (!previous && campaign.maxUses && campaign.uses >= campaign.maxUses)) {
        rate.count++;
        await store.put(rateKey, rate);
        await store.setAlarm(now + 3600000);
        const reason = !campaign ? 'invalid_code'
          : !this.active(campaign) ? 'campaign_inactive'
          : 'campaign_full';
        return json({ error: reason }, 403);
      }
      const token = random();
      const tokenKey = 'session/' + await digest(token);
      if (previous) await store.delete(previous);
      else { campaign.uses++; await store.put('campaign/' + id, campaign); }
      await store.put(tokenKey, { campaign: id });
      await store.put(deviceKey, tokenKey);
      return json({ token, campaign: campaign.name });
    }
    if (path === '/manifest' && request.method === 'GET') {
      if (!/^Bearer [a-f0-9]{64}$/.test(auth)) return json({ error: 'unauthorized' }, 401);
      const session = await store.get('session/' + await digest(auth.slice(7)));
      const campaign = session ? await store.get('campaign/' + session.campaign) : null;
      if (!this.active(campaign)) return json({ error: 'revoked' }, 403);
      if (!campaign.manifest) return json({ error: 'no_build' }, 404);
      return new Response(campaign.manifest, { headers: { 'content-type': 'application/json', 'cache-control': 'no-store' } });
    }
    return json({ error: 'not_found' }, 404);
  }
  async alarm() {
    const rates = await this.ctx.storage.list({ prefix: 'rate/' });
    for (const [key, value] of rates) if (Date.now() - value.start >= 600000) await this.ctx.storage.delete(key);
  }
}
export default {
  fetch(request, env) { return env.BETA.get(env.BETA.idFromName('registry')).fetch(request); }
};
