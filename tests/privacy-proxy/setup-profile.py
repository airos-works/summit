"""Point a Summit test profile at the fixture (#473). On the browser machine:

  python3 setup-profile.py PROFILE_FOLDER http://FIXTURE:8950 http|socks|socks-local|pac|none

Summit must have made the profile once (start it with --profile FOLDER, quit):
this merges the fixture's network settings (its proxy, secure DNS off) and the
probe certificate's exceptions into that profile.json. Run it while that Summit
is not running.
"""
import json, os, sys, urllib.request

folder, fixture, kind = sys.argv[1], sys.argv[2].rstrip('/'), sys.argv[3]
path = os.path.join(folder, 'profile.json')
profile = json.load(open(path))
with urllib.request.urlopen('%s/setup/profile.json?proxy=%s' % (fixture, kind), timeout=15) as response:
    wanted = json.loads(response.read().decode())
profile.setdefault('network', {}).update(wanted['network'])
hosts = {item['host'] for item in wanted['trustedCertificates']}
profile['trustedCertificates'] = [item for item in profile.get('trustedCertificates', []) if item.get('host') not in hosts] \
    + wanted['trustedCertificates']
with open(path + '.tmp', 'w') as out:
    json.dump(profile, out, indent=1)
os.replace(path + '.tmp', path)
print('profile', path, 'proxy', json.dumps(profile['network'].get('proxy')))
