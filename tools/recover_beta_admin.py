#!/usr/bin/env python3
"""恢复既有内测服务管理权限；只更新 ADMIN_TOKEN，保留邀请码密钥和所有会话。"""
import argparse, hashlib, json, os, secrets, time
from pathlib import Path
import requests
import channel_release as channels
import deploy_beta_service as deploy

WORKER = 'qtox-beta-channel'

def recover(credential, release_config, admin_path):
    admin_path = Path(admin_path).resolve()
    if admin_path.is_relative_to(channels.ROOT):
        raise ValueError('管理凭据必须放仓库外')
    cfg = json.loads(Path(release_config).read_text(encoding='utf-8-sig'))
    channels.config = lambda: cfg
    channels.BUILD = Path('C:/qtox_Build/maintenance/beta-recovery')
    channels.BUILD.mkdir(parents=True, exist_ok=True)
    # 使用私有存储回读正式记录，只读取小 JSON，不读取软件包。
    channels.release.CONFIG_FILE = Path(release_config)
    store = channels.storage()
    roots = ['manifest.json', 'manifest-v2.json', 'update-baseline.json', 'release-index.json']
    def stable_hashes():
        return {key:hashlib.sha256(store.get_object(Bucket='tox',Key=key)['Body'].read(1048576)).hexdigest() for key in roots}
    before = stable_hashes()
    response = requests.get('https://tox.ccwu.cc/beta-service.json', timeout=30)
    response.raise_for_status()
    service = channels.verified(response.content)['serviceUrl'].rstrip('/')
    if not service.startswith('https://qtox-beta-channel.') or not service.endswith('.workers.dev'):
        raise ValueError('现有服务地址不匹配，禁止恢复其他服务')
    if admin_path.exists():
        saved = json.loads(admin_path.read_text(encoding='utf-8-sig'))
        if saved.get('service_url') != service: raise ValueError('管理凭据归属不符')
        check = requests.get(service+'/admin/campaigns',headers={'Authorization':'Bearer '+saved['admin_token']},timeout=30)
        if check.status_code == 200:
            print('现有管理凭据有效，无需更换。');return
        if check.status_code != 401: raise RuntimeError('服务异常，禁止更换管理凭据')
    token = deploy.deployment_token(credential,cfg['account_id'],WORKER)
    headers = {'Authorization':'Bearer '+token}
    endpoint = deploy.API+'/accounts/'+cfg['account_id']+'/workers/scripts/'+WORKER
    settings = requests.get(endpoint+'/settings',headers=headers,timeout=30)
    settings.raise_for_status()
    bindings = settings.json()['result']['bindings']
    if not any(b['name']=='CODE_SECRET' and b['type']=='secret_text' for b in bindings):
        raise RuntimeError('原邀请码密钥缺失，禁止覆盖或重建')
    saved = {'service_url':service,'admin_token':secrets.token_hex(32),'code_secret_managed_remotely':True}
    admin_path.parent.mkdir(parents=True,exist_ok=True)
    temporary = admin_path.with_suffix('.pending.json')
    temporary.write_text(json.dumps(saved,indent=2),encoding='utf-8');os.chmod(temporary,0o600)
    os.replace(temporary,admin_path)
    result = requests.put(endpoint+'/secrets',headers=headers,json={'name':'ADMIN_TOKEN','text':saved['admin_token'],'type':'secret_text'},timeout=30)
    if not result.ok or not result.json().get('success'): raise RuntimeError('管理权限恢复失败；已保留本地恢复记录，不修改邀请码密钥')
    for attempt in range(5):
        check = requests.get(service+'/admin/campaigns',headers={'Authorization':'Bearer '+saved['admin_token']},timeout=30)
        if check.status_code == 200:break
        time.sleep(1)
    check.raise_for_status()
    after = stable_hashes()
    if before != after:raise RuntimeError('正式记录有变化，停止后续操作')
    proof = {'service_url':service,'admin_restored':True,'code_secret_changed':False,'stable_before':before,'stable_after':after,'campaigns':check.json()}
    (channels.BUILD/'admin-recovery-proof.json').write_text(json.dumps(proof,ensure_ascii=False,indent=2),encoding='utf-8')
    print('管理权限已恢复；原邀请码密钥、用户会话和正式更新记录均保留。')
    print('管理凭据：'+str(admin_path))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--credential-file',required=True);p.add_argument('--release-config',required=True);p.add_argument('--admin-config',required=True)
    a=p.parse_args();recover(a.credential_file,a.release_config,a.admin_config)
