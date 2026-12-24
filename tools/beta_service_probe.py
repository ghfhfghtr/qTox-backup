#!/usr/bin/env python3
"""线上资格验收：仅使用真实旧正式包的清单，不发布假新版、不下载安装包。"""
import argparse
import copy
from datetime import datetime, timedelta, timezone
import hashlib
import json
from pathlib import Path
import uuid
import requests
import os
import re
import channel_release as channels

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--admin-config', required=True)
    p.add_argument('--record', required=True, help='仓库外的临时验收码文件')
    p.add_argument('--close', action='store_true')
    args = p.parse_args()
    target = Path(args.record).resolve()
    if target.is_relative_to(channels.ROOT): raise ValueError('验收码文件必须在仓库外')
    if args.close:
        record = json.loads(target.read_text(encoding='utf-8-sig'))
        channels.admin(args, '/admin/campaigns/' + record['id'], 'PATCH', {'active': False})
        print('临时验收轮次已关闭'); return
    if target.exists(): raise ValueError('验收记录已存在，先关闭或使用新记录路径')
    admin = json.loads(Path(args.admin_config).read_text(encoding='utf-8-sig'))
    base = admin['service_url'].rstrip('/')
    s3 = channels.storage()
    stable = s3.get_object(Bucket='tox', Key='manifest.json')['Body'].read(1048576)
    initial = hashlib.sha256(stable).hexdigest()
    payload = copy.deepcopy(channels.verified(stable))
    if not re.fullmatch(r'[0-9]{10,14}', str(payload.get('build',''))): raise ValueError('正式清单缺少有效构建身份')
    campaign = channels.admin(args, '/admin/campaigns', 'POST', {
        'name': '自动验收临时轮次', 'expiresAt': (datetime.now(timezone.utc)+timedelta(hours=1)).isoformat(), 'maxUses': 30
    }).json()
    target.write_text(json.dumps(campaign, ensure_ascii=False, indent=2), encoding='utf-8'); os.chmod(target, 0o600)
    payload['channel'] = 'beta'
    # 验收复用正式包的真实构建编号，禁止伪造高版本或发布假更新。
    payload['releases'] = [entry for entry in payload['releases'] if entry['to'] == payload['latest']]
    for entry in payload['releases']: entry['build'] = payload['build']
    channels.admin(args, '/admin/campaigns/' + campaign['id'] + '/manifest', 'PUT', json.loads(channels.signed(payload)))
    if requests.get(base+'/manifest', timeout=20).status_code != 401: raise RuntimeError('未认证访问未被拦截')
    invalid = requests.post(base+'/join', json={'code': 'not-code', 'device': str(uuid.uuid4())}, timeout=20)
    if invalid.status_code != 403: raise RuntimeError('无效码未被拦截')
    enrolled = requests.post(base+'/join', json={'code': campaign['code'], 'device': str(uuid.uuid4())}, timeout=20)
    enrolled.raise_for_status()
    token = enrolled.json()['token']
    authenticated = requests.get(base+'/manifest', headers={'Authorization': 'Bearer '+token}, timeout=20)
    authenticated.raise_for_status()
    if channels.verified(authenticated.content) != payload: raise RuntimeError('线上内测清单验签或内容失败')
    alias = channels.admin(args, '/admin/campaigns/'+campaign['id']+'/invite', 'POST', {}).json()
    if alias['id'] != campaign['id']: raise RuntimeError('补发码改变了轮次')
    if requests.get(base+'/manifest', headers={'Authorization':'Bearer '+token}, timeout=20).status_code != 200:
        raise RuntimeError('补发码破坏已有会话')
    alias_join = requests.post(base+'/join', json={'code':alias['code'], 'device':str(uuid.uuid4())}, timeout=20)
    alias_join.raise_for_status()
    old_join = requests.post(base+'/join', json={'code':campaign['code'], 'device':str(uuid.uuid4())}, timeout=20)
    old_join.raise_for_status()
    channels.admin(args, '/admin/campaigns/'+campaign['id'], 'PATCH', {'active': False})
    if requests.get(base+'/manifest', headers={'Authorization': 'Bearer '+token}, timeout=20).status_code != 403:
        raise RuntimeError('撤销资格未生效')
    channels.admin(args, '/admin/campaigns/'+campaign['id'], 'PATCH', {'active': True})
    current = s3.get_object(Bucket='tox', Key='manifest.json')['Body'].read(1048576)
    if hashlib.sha256(current).hexdigest() != initial: raise RuntimeError('正式入口发生变化')
    target.write_text(json.dumps(campaign, ensure_ascii=False, indent=2), encoding='utf-8')
    proof = {'unauthenticated': 401, 'invalid_code': 403, 'joined': enrolled.status_code,
             'manifest_signature': True, 'revocation': 403, 'stable_unchanged': True,
             'package_downloads': 0, 'campaign_id': campaign['id'], 'alias_and_old_code_valid': True, 'existing_session_preserved': True, 'real_build': payload['build']}
    (channels.BUILD/'live-service-proof.json').write_text(json.dumps(proof, indent=2), encoding='utf-8')
    print('线上资格、无效码、私有清单签名及撤销检查通过，正式入口未变，整包下载为零。')
    print('临时验收记录已保存，请完成原生客户端测试后运行--close关闭。')

if __name__ == '__main__': main()
