#!/usr/bin/env python3
"""部署独立内测服务；凭据与内测码交付文件放仓库外，不推进正式更新基线。"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import subprocess
import requests
import channel_release as channels

API = 'https://api.cloudflare.com/client/v4'

def deployment_token(path, account, worker=None):
    source = Path(path).read_text(encoding='utf-8-sig')
    candidates = list(dict.fromkeys(re.findall(r'(?<![A-Za-z0-9_-])[A-Za-z0-9_-]{35,100}(?![A-Za-z0-9_-])', source)))
    for value in candidates:
        headers = {'Authorization': 'Bearer ' + value}
        for endpoint in ['/accounts/' + account + '/tokens/verify', '/user/tokens/verify']:
            r = requests.get(API + endpoint, headers=headers, timeout=20)
            if r.status_code == 200 and r.json().get('success'):
                if worker:
                    check = requests.get(API + '/accounts/' + account + '/workers/scripts/' + worker + '/settings', headers=headers, timeout=20)
                    if not check.ok or not check.json().get('success'): continue
                return value
    raise RuntimeError('未找到有效的账号部署令牌')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--credential-file', required=True)
    parser.add_argument('--admin-config', required=True)
    args = parser.parse_args()
    secret_path = Path(args.admin_config).resolve()
    if secret_path.is_relative_to(channels.ROOT): raise ValueError('管理密钥必须保存到源码仓库外')
    account = channels.config()['account_id']
    token = deployment_token(args.credential_file, account, 'qtox-beta-channel' if secret_path.exists() else None)
    headers = {'Authorization': 'Bearer ' + token}
    existing = requests.get(API + '/accounts/' + account + '/workers/scripts', headers=headers, timeout=20)
    existing.raise_for_status()
    worker_exists = any(item['id'] == 'qtox-beta-channel' for item in existing.json()['result'])
    if worker_exists and not secret_path.exists(): raise RuntimeError('同名服务已存在但缺少归属记录，拒绝覆盖')
    secrets_config = json.loads(secret_path.read_text(encoding='utf-8-sig')) if secret_path.exists() else {
        'admin_token': secrets.token_hex(32), 'code_secret': secrets.token_hex(32)
    }
    if 'code_secret' not in secrets_config and not (worker_exists and secrets_config.get('code_secret_managed_remotely')):
        raise RuntimeError('邀请码密钥仅保存在现有服务时，禁止创建新服务或覆盖密钥')
    secret_path.parent.mkdir(parents=True, exist_ok=True)
    secret_path.write_text(json.dumps(secrets_config, indent=2), encoding='utf-8')
    os.chmod(secret_path, 0o600)
    s3 = channels.storage()
    roots = ['manifest.json', 'manifest-v2.json', 'update-baseline.json', 'release-index.json']
    def hashes():
        return {key: hashlib.sha256(s3.get_object(Bucket='tox', Key=key)['Body'].read(1048576)).hexdigest() for key in roots}
    before = hashes()
    output = channels.BUILD / 'worker-deploy'
    output.mkdir(parents=True, exist_ok=True)
    config = json.loads((channels.ROOT/'tools/beta-service/wrangler.json').read_text())
    config['account_id'] = account
    config['main'] = str(channels.ROOT/'tools/beta-service/worker.mjs')
    path = output/'wrangler.json'
    path.write_text(json.dumps(config), encoding='utf-8')
    env = dict(os.environ, CLOUDFLARE_API_TOKEN=token, CLOUDFLARE_ACCOUNT_ID=account, WRANGLER_SEND_METRICS='false')
    command = shutil.which('wrangler.cmd') or shutil.which('wrangler')
    if not command: raise RuntimeError('未安装 Wrangler')
    result = subprocess.run([command, 'deploy', '--config', str(path)], env=env, capture_output=True, text=True,
                            encoding='utf-8', errors='replace')
    if result.returncode:
        print(result.stdout.replace(token, '[隐藏]'))
        print(result.stderr.replace(token, '[隐藏]'))
        raise RuntimeError('Workers 部署失败，未更新公开入口')
    match = re.search(r'https://qtox-beta-channel\.[a-zA-Z0-9.-]+\.workers\.dev', result.stdout)
    if not match: raise RuntimeError('部署输出缺少服务地址，未更新公开入口')
    secrets_config['service_url'] = match.group(0)
    # 先保存恢复所需凭据，避免部署途中失败后失去服务管理能力。
    secret_path.parent.mkdir(parents=True, exist_ok=True)
    secret_path.write_text(json.dumps(secrets_config, indent=2), encoding='utf-8')
    os.chmod(secret_path, 0o600)
    bindings = [('ADMIN_TOKEN', 'admin_token')]
    if 'code_secret' in secrets_config:
        bindings.append(('CODE_SECRET', 'code_secret'))
    elif not (worker_exists and secrets_config.get('code_secret_managed_remotely')):
        raise RuntimeError('缺少原邀请码密钥，禁止生成新密钥覆盖既有邀请码')
    for name, field in bindings:
        r = requests.put(API + '/accounts/' + account + '/workers/scripts/qtox-beta-channel/secrets',
            headers=headers, json={'name': name, 'text': secrets_config[field], 'type': 'secret_text'}, timeout=30)
        if not r.ok or not r.json().get('success'): raise RuntimeError('服务密钥设置失败，未更新公开入口')
    check = requests.get(secrets_config['service_url'] + '/admin/campaigns',
        headers={'Authorization': 'Bearer ' + secrets_config['admin_token']}, timeout=30)
    if check.status_code != 200: raise RuntimeError('部署后管理接口验证失败')
    signed_config = channels.signed({'schema': 2, 'serviceUrl': secrets_config['service_url']})
    channels.put_small(s3, 'beta-service.json', signed_config)
    public = requests.get('https://tox.ccwu.cc/beta-service.json', timeout=30)
    if public.status_code != 200 or public.content != signed_config: raise RuntimeError('公开内测入口尚未生效')
    after = hashes()
    if before != after: raise RuntimeError('正式入口在部署期间发生变化，需要重新核对')
    (channels.BUILD/'service-deployment-proof.json').write_text(json.dumps({
        'service_url': secrets_config['service_url'], 'stable_before': before, 'stable_after': after,
        'config_verified': channels.verified(public.content)['serviceUrl'] == secrets_config['service_url']
    }, indent=2), encoding='utf-8')
    print('内测服务已部署并回读验签；正式 manifest 和更新基线未修改。')
    print('服务地址：' + secrets_config['service_url'])
    print('管理凭据：' + str(secret_path))

if __name__ == '__main__': main()
