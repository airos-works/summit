"""Rebuild the small management API packages for ports that only read archives."""
import json
from pathlib import Path
from zipfile import ZipFile, ZipInfo


def package(name, manifest, messages=None):
    with ZipFile(Path(__file__).with_name(name + '.zip'), 'w') as archive:
        archive.writestr(ZipInfo('manifest.json'), json.dumps(manifest))
        if messages:
            archive.writestr(ZipInfo('_locales/en/messages.json'), json.dumps(messages))


package('managed', {
    'manifest_version': 3, 'name': '__MSG_title__', 'short_name': '__MSG_SHORT__',
    'description': '__MSG_about__', 'default_locale': 'en', 'version': '1.0',
    'homepage_url': 'https://site.example/', 'version_name': 'Early access',
    'options_ui': {'page': '/settings.html'}, 'options_page': 'legacy.html',
    'icons': {'24': '/badge.png', '64': 'large.png', 'bad': 'old.png', '32': False},
    'permissions': ['storage', 'https://old.example/*', 'bookmarks', 12],
    'host_permissions': ['https://site.example/*', False],
}, {'Title': {'message': 'Page tools'}, 'short': {'message': 'Tools'}, 'about': {'message': 'Read pages'}})
package('legacy-theme', {
    'manifest_version': 2, 'name': 'Pines', 'version': '2', 'theme': {},
    'permissions': ['https://tree.example/*', 'tabs'], 'options_page': 'colors.html',
    'host_permissions': ['<all_urls>'],
})
