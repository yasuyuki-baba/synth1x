"""Candidate archive contracts with self-authored bundles and no SDK requirement."""
import importlib.util
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
from xml.etree import ElementTree
import zipfile

SPEC = importlib.util.spec_from_file_location(
    'package_native', Path(__file__).resolve().parents[1] / 'Synth1X/scripts/package_native.py')
packager = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(packager)
SDK_SPEC = importlib.util.spec_from_file_location(
    'prepare_native_sdks', Path(__file__).resolve().parents[1] / 'tools/prepare_native_sdks.py')
sdk_setup = importlib.util.module_from_spec(SDK_SPEC)
SDK_SPEC.loader.exec_module(sdk_setup)

INSTALLER_SPEC = importlib.util.spec_from_file_location(
    'native_installers', Path(__file__).resolve().parents[1] /
    'Synth1X/scripts/native_installers.py')
installers = importlib.util.module_from_spec(INSTALLER_SPEC)
sys.modules[INSTALLER_SPEC.name] = installers
INSTALLER_SPEC.loader.exec_module(installers)

MAC_NOTICES = {
    'Red-Sweater-LICENSE.txt': 'Synth1X/resources/RED-SWEATER-LICENSE.txt',
}
LIBARCHIVE_NOTICES = 'third_party/libarchive/NOTICES'


class LicenseNotices(unittest.TestCase):
    def test_libarchive_preserves_required_notices_beyond_leading_headers(self):
        path = packager.ROOT / LIBARCHIVE_NOTICES
        notices = path.read_text(encoding='utf-8')
        for source in (path.parent / 'libarchive').glob('*.[ch]'):
            text = source.read_text(encoding='utf-8', errors='replace')
            for block in re.findall(r'/\*.*?\*/', text, re.DOTALL):
                if re.search(r'redistributions in binary|appear in all copies', block, re.I):
                    self.assertTrue(block in notices, f'Missing license block from {source.name}')


class MacInstallerSigning(unittest.TestCase):
    def test_signs_component_copies_then_outer_containers_only_when_requested(self):
        for signed in (False, True):
            with self.subTest(signed=signed), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                payload = root / 'payload'
                payload.mkdir()
                for suffix, _, _ in installers.MAC_PRODUCTS:
                    (payload / f'Synth1X.{suffix}').mkdir()
                (payload / 'Synth1X.app/Contents/PlugIns/Synth1XUnit.appex').mkdir(parents=True)
                for filename in ('LICENSE', 'INSTALL.md', 'MIGRATION.md',
                                 'migrate-synth2.sh', 'dependencies.json'):
                    (payload / filename).write_text('fixture', encoding='utf-8')
                source_url = b'https://github.com/yasuyuki-baba/synth1x/tree/' + b'a' * 40
                (payload / 'README.txt').write_bytes(source_url)
                (payload / 'notices').mkdir()
                for name, source in MAC_NOTICES.items():
                    shutil.copyfile(packager.ROOT / source, payload / 'notices' / name)
                keychain = root / 'signing.keychain-db'
                signing = installers.MacSigning(keychain, 'APP', 'INSTALLER') if signed else None
                calls = []

                def run(args, *, check):
                    self.assertTrue(check)
                    calls.append(args)
                    if args[:2] == ['codesign', '--force']:
                        signature = args[-1] / 'Contents' / '_CodeSignature'
                        signature.mkdir(parents=True)
                        resources = signature / 'CodeResources'
                        resources.write_text('fixture', encoding='utf-8')
                        if os.name != 'nt':
                            self.assertEqual(resources.stat().st_mode & 0o777, 0o644)
                    if args[:2] == ['pkgbuild', '--analyze']:
                        if os.name != 'nt':
                            self.assertEqual(args[3].stat().st_mode & 0o777, 0o755)
                        args[-1].write_bytes(plistlib.dumps([{'BundleHasStrictIdentifier': True}]))

                dmg = root / 'Synth1X-macos.dmg'
                previous_umask = os.umask(0o077)
                try:
                    with patch.object(installers.subprocess, 'run', side_effect=run):
                        installers.build_macos_installer(payload, dmg, '0.1.0', '0.1.0',
                                                         signing=signing)
                    if os.name != 'nt':
                        self.assertEqual(os.umask(0o077), 0o077)
                finally:
                    os.umask(previous_umask)
                bundle_signatures = [a for a in calls if a[:2] == ['codesign', '--force']]
                productbuild = next(a for a in calls if a[0] == 'productbuild')
                distribution = ElementTree.parse(productbuild[2])
                choices = {c.get('id'): c for c in distribution.findall('choice')}
                locations = {'app': '/Applications', 'vst3': '/Library/Audio/Plug-Ins/VST3',
                             'clap': '/Library/Audio/Plug-Ins/CLAP'}
                self.assertEqual(set(choices), set(locations))
                self.assertEqual(choices['app'].get('title'), 'Standalone app and AUv3')
                for key, choice in choices.items():
                    self.assertEqual(choice.get('start_selected'), 'true')
                    self.assertEqual(choice.find('pkg-ref').get('id'),
                                     f'io.github.yasuyuki-baba.synth1x.installer.{key}')
                packages = [a for a in calls if a[:2] == ['pkgbuild', '--root']]
                self.assertEqual({a[-1].stem: a[a.index('--install-location') + 1] for a in packages},
                                 locations)
                for package in packages:
                    settings, = plistlib.loads(package[4].read_bytes())
                    self.assertFalse(settings['BundleIsRelocatable'])
                    self.assertEqual(settings['BundleOverwriteAction'], 'upgrade')
                    self.assertEqual(settings['BundleHasStrictIdentifier'], package[-1].stem != 'app')
                create = next(a for a in calls if a[:2] == ['hdiutil', 'create'])
                image = create[3]
                self.assertIn(source_url, (image / 'README.txt').read_bytes())
                for name, source in MAC_NOTICES.items():
                    self.assertEqual((image / 'notices' / name).read_bytes(),
                                     (packager.ROOT / source).read_bytes())
                if signed:
                    self.assertEqual([a[-1].name for a in bundle_signatures], [
                        'Synth1XUnit.appex', 'Synth1X.app', 'Synth1X.vst3', 'Synth1X.clap'])
                    self.assertEqual(bundle_signatures[0][-1], bundle_signatures[1][-1]
                                     / 'Contents/PlugIns/Synth1XUnit.appex')
                    for sign, entitlements in zip(bundle_signatures, ['Synth1XUnit.entitlements',
                                                                     'Sandbox.entitlements']):
                        path = sign[sign.index('--entitlements') + 1]
                        self.assertEqual(path, packager.ROOT / 'Synth1X/apple' / entitlements)
                        self.assertTrue(plistlib.loads(path.read_bytes())['com.apple.security.app-sandbox'])
                    for plugin in bundle_signatures[2:]:
                        self.assertNotIn('--entitlements', plugin)
                    for sign in bundle_signatures:
                        self.assertIn('runtime', sign)
                        self.assertIn(keychain, sign)
                        self.assertNotIn(payload, sign[-1].parents)
                        self.assertLess(calls.index(sign), calls.index(productbuild))
                    self.assertIn('INSTALLER', productbuild)
                    dmg_signature = next(a for a in calls if a[:2] == ['codesign', '--timestamp'])
                    self.assertEqual(dmg_signature[-1], dmg)
                    self.assertLess(calls.index(productbuild), calls.index(create))
                    self.assertLess(calls.index(create), calls.index(dmg_signature))
                    self.assertTrue(any(a[:2] == ['pkgutil', '--check-signature'] for a in calls))
                else:
                    self.assertFalse(any(a[0] in ('codesign', 'pkgutil') for a in calls))
                    self.assertNotIn('--sign', productbuild)


class MigrationScripts(unittest.TestCase):
    def test_preview_and_copy_preserve_existing_and_legacy_data(self):
        with tempfile.TemporaryDirectory(prefix='migration test ') as work:
            directory = Path(work)
            scripts = Path(__file__).resolve().parents[1] / 'tools'
            environment = os.environ.copy()
            if os.name == 'nt':
                data, config = directory / 'Roaming', directory / 'Local'
                environment.update(APPDATA=str(data), LOCALAPPDATA=str(config))
                command = ['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass',
                           '-File', str(scripts / 'migrate-synth2.ps1')]
                flag = '-Apply'
            else:
                if sys.platform == 'darwin':
                    environment['HOME'] = str(directory)
                    data = config = directory / 'Library' / 'Application Support'
                else:
                    data, config = directory / 'Data', directory / 'Config'
                    environment.update(XDG_DATA_HOME=str(data), XDG_CONFIG_HOME=str(config))
                command = ['bash', str(scripts / 'migrate-synth2.sh')]
                flag = '--apply'

            source, destination = data / 'Synth2', data / 'Synth1X'
            files = {
                source / 'Library' / 'Warm Pad.sy1': b'patch',
                source / 'Library' / 'tags' / 'Preset.tags': b'manual tags',
                source / 'Library' / '.synth2-tags.cache': b'cache',
                source / 'Library' / '.archives.cache': b'archive cache',
                source / 'preset-directory': b'custom library',
                source / 'standalone.state': b'patch state',
                config / 'Synth2' / 'settings.ini': b'audio and MIDI settings',
            }
            for path, contents in files.items():
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(contents)

            def run(*arguments):
                result = subprocess.run(command + list(arguments), env=environment,
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                return result.stdout

            self.assertIn('Preview only', run())
            self.assertFalse(destination.exists())
            self.assertFalse((config / 'Synth1X').exists())
            (destination / 'Library').mkdir(parents=True)
            existing = destination / 'Library' / 'Warm Pad.sy1'
            existing.write_bytes(b'existing patch')

            for _ in range(2):
                output = run(flag)
                self.assertIn('Keep existing', output)
                self.assertIn('Custom library', output)
                self.assertEqual(existing.read_bytes(), b'existing patch')
                self.assertEqual((destination / 'Library' / 'tags' / 'Preset.tags').read_bytes(),
                                 b'manual tags')
                self.assertEqual((destination / 'standalone.state').read_bytes(), b'patch state')
                self.assertEqual((config / 'Synth1X' / 'settings.ini').read_bytes(),
                                 b'audio and MIDI settings')
                self.assertFalse((destination / 'Library' / '.synth2-tags.cache').exists())
                self.assertFalse((destination / 'Library' / '.archives.cache').exists())
                self.assertFalse((destination / 'preset-directory').exists())
                for path, contents in files.items():
                    self.assertEqual(path.read_bytes(), contents)


class CandidatePackages(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.build = self.root / 'build'
        self.output = self.root / 'dist'
        self.manifest = self.root / 'dependencies.json'
        self.manifest.write_text(json.dumps({'product_commit': 'a' * 40,
                                             'iplug2': 'b' * 40}))
        (self.root / 'MIGRATION.md').write_text('# Upgrading from Synth2\n')
        for name in [
            'LICENSE', 'INSTALL.md', 'tools/migrate-synth2.ps1', 'tools/migrate-synth2.sh',
            'third_party/miniz/LICENSE', 'third_party/tinyxml2/LICENSE',
            'third_party/libarchive/COPYING',
            'third_party/xz/COPYING', 'third_party/xz/COPYING.0BSD',
            'Synth1X/resources/IPLUG2-LICENSE.txt', 'Synth1X/resources/RTMIDI-LICENSE.txt',
            'Synth1X/resources/fonts/LICENSE.txt',
            'modules/iPlug2/Dependencies/IPlug/VST3_SDK/LICENSE.txt',
            'modules/iPlug2/Dependencies/IPlug/CLAP_SDK/LICENSE',
            'modules/iPlug2/Dependencies/IPlug/CLAP_HELPERS/LICENSE',
            'modules/iPlug2/Dependencies/IPlug/RTAudio/LICENSE',
            'modules/iPlug2/Dependencies/IGraphics/NanoVG/LICENSE.txt',
            'modules/iPlug2/Dependencies/IGraphics/NanoSVG/LICENSE.txt',
            'modules/iPlug2/Dependencies/IGraphics/MetalNanoVG/LICENSE',
            'modules/iPlug2/IPlug/Extras/HIIR/license.txt',
            'modules/iPlug2/Dependencies/IGraphics/NanoVG/example/LICENSE_OFL.txt',
        ]:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('Self-authored placeholder notice\n')
        for name in [LIBARCHIVE_NOTICES, *MAC_NOTICES.values()]:
            shutil.copyfile(packager.ROOT / name, self.root / name)

    def binary(self, relative):
        path = self.build / 'out' / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'Self-authored binary placeholder')
        path.chmod(0o755)
        return path

    def macos_products(self):
        header = self.build / 'generated/version/BuildVersion.h'
        header.parent.mkdir(parents=True)
        header.write_text('#define SYNTH1X_VERSION_STR "1.2.3-rc.1"\n'
                          '#define SYNTH1X_FILE_VERSION 1,2,3,0\n')
        for suffix in ('vst3', 'clap', 'app'):
            binary = self.binary(f'Synth1X.{suffix}/Contents/MacOS/Synth1X')
            app = suffix == 'app'
            identifier = 'io.github.yasuyuki-baba.' + ('' if app else suffix + '.') + 'Synth1X'
            info = dict(CFBundleExecutable='Synth1X', CFBundleShortVersionString='1.2.3',
                        CFBundleVersion='1.2.3', CFBundleIdentifier=identifier,
                        CFBundlePackageType='APPL' if app else 'BNDL')
            (binary.parents[1] / 'Info.plist').write_bytes(plistlib.dumps(info))
        unit = self.binary('Synth1X.app/Contents/PlugIns/Synth1XUnit.appex/Contents/MacOS/Synth1XUnit')
        component = dict(type='aumu', subtype='Sy1X', manufacturer='BABA', version=0x010203)
        extension = dict(NSExtensionPrincipalClass='Synth1XViewController',
                         NSExtensionPointIdentifier='com.apple.AudioUnit-UI',
                         NSExtensionAttributes=dict(AudioComponents=[component]))
        info = dict(CFBundleExecutable='Synth1XUnit', CFBundleShortVersionString='1.2.3',
                    CFBundleVersion='1.2.3', CFBundleIdentifier='io.github.yasuyuki-baba.Synth1X.AUv3',
                    CFBundlePackageType='XPC!', NSExtension=extension)
        (unit.parents[1] / 'Info.plist').write_bytes(plistlib.dumps(info))
        return unit

    def test_windows_requires_all_products_and_excludes_unrelated_files(self):
        self.binary('Synth1X.vst3/Contents/x86_64-win/Synth1X.vst3')
        self.binary('Synth1X.clap')
        self.binary('Synth1X.exe')
        self.binary('unrelated.pdb')
        result = packager.package(self.root, self.build, 'windows',
                                  self.manifest, self.output)
        with zipfile.ZipFile(result) as archive:
            names = archive.namelist()
            for name in ['Synth1X/Synth1X.exe', 'Synth1X/Synth1X.clap',
                         'Synth1X/Synth1X.vst3/Contents/x86_64-win/Synth1X.vst3',
                         'Synth1X/notices/NanoVG-LICENSE.txt', 'Synth1X/LICENSE',
                         'Synth1X/notices/NanoSVG-LICENSE.txt', 'Synth1X/notices/RtAudio-LICENSE',
                         'Synth1X/INSTALL.md', 'Synth1X/notices/miniz-LICENSE',
                         'Synth1X/notices/libarchive-COPYING', 'Synth1X/notices/libarchive-NOTICES',
                         'Synth1X/notices/xz-COPYING', 'Synth1X/notices/xz-COPYING.0BSD',
                         'Synth1X/notices/tinyxml2-LICENSE', 'Synth1X/notices/fonts-LICENSE.txt',
                         'Synth1X/notices/RtMidi-LICENSE.txt',
                         'Synth1X/notices/iPlug2-LICENSE.txt', 'Synth1X/notices/VST3-LICENSE.txt',
                         'Synth1X/notices/CLAP-LICENSE', 'Synth1X/notices/CLAP-helpers-LICENSE']:
                self.assertIn(name, names)
            self.assertNotIn('Synth1X/unrelated.pdb', names)
            self.assertNotIn('Synth1X/notices/MetalNanoVG-LICENSE', names)
            for name in MAC_NOTICES:
                self.assertNotIn('Synth1X/notices/' + name, names)
            self.assertEqual(archive.read('Synth1X/notices/libarchive-NOTICES'),
                             (packager.ROOT / LIBARCHIVE_NOTICES).read_bytes())
            self.assertFalse(any('/Extras/' in name or '/example/' in name for name in names))
            self.assertEqual(archive.read('Synth1X/INSTALL.md'),
                             (self.root / 'INSTALL.md').read_bytes())
            self.assertEqual(archive.read('Synth1X/MIGRATION.md'),
                             (self.root / 'MIGRATION.md').read_bytes())
            self.assertEqual(archive.read('Synth1X/migrate-synth2.ps1'),
                             (self.root / 'tools/migrate-synth2.ps1').read_bytes())
            readme = archive.read('Synth1X/README.txt')
            self.assertEqual(readme.splitlines()[0], b'Synth1X native package')
            self.assertIn(b'INSTALL.md', readme)
            self.assertIn(b'MIGRATION.md', readme)
            self.assertIn(b'notices/fonts-LICENSE.txt', readme)
            self.assertEqual(archive.read('Synth1X/notices/fonts-LICENSE.txt'),
                             (self.root / 'Synth1X/resources/fonts/LICENSE.txt').read_bytes())
            self.assertEqual(archive.read('Synth1X/dependencies.json'),
                             self.manifest.read_bytes())
        with self.assertRaisesRegex(ValueError, 'replace'):
            packager.package(self.root, self.build, 'windows', self.manifest, self.output)

    @unittest.skipIf(os.name == 'nt', 'Symlink creation requires Windows developer privileges')
    def test_macos_preserves_executable_modes_and_bundle_symlinks(self):
        unit = self.macos_products()
        unit.chmod(0o700)
        plugins = unit.parents[3]
        plugins.chmod(0o700)
        self.binary('Synth1X.component/Contents/MacOS/Synth1X')  # Stale AUv2 in an old build tree.
        (self.build / 'out/Synth1X.app/Contents/current').symlink_to('MacOS/Synth1X')
        result = packager.package(self.root, self.build, 'macos',
                                  self.manifest, self.output)
        with tarfile.open(result) as archive:
            self.assertNotIn('Synth1X/Synth1X.component', archive.getnames())
            for name in ('Destroy-FX-LICENSE.txt', 'RtAudio-LICENSE', 'RtMidi-LICENSE.txt'):
                self.assertNotIn('Synth1X/notices/' + name, archive.getnames())
            self.assertIn(b'Synth1X.app', archive.extractfile('Synth1X/README.txt').read())
            executable = archive.getmember('Synth1X/' + unit.relative_to(self.build / 'out').as_posix())
            self.assertEqual(executable.mode, 0o755)
            self.assertEqual(archive.getmember('Synth1X/Synth1X.app/Contents/PlugIns').mode, 0o755)
            self.assertEqual(archive.getmember('Synth1X/README.txt').mode, 0o644)
            self.assertEqual(plugins.stat().st_mode & 0o777, 0o700)
            self.assertEqual(unit.stat().st_mode & 0o777, 0o700)
            self.assertIn('Synth1X/notices/MetalNanoVG-LICENSE', archive.getnames())
            self.assertIn(b'https://github.com/yasuyuki-baba/synth1x/tree/' + b'a' * 40,
                          archive.extractfile('Synth1X/README.txt').read())
            for name, source in MAC_NOTICES.items():
                self.assertEqual(archive.extractfile('Synth1X/notices/' + name).read(),
                                 (packager.ROOT / source).read_bytes())
            self.assertEqual(archive.extractfile('Synth1X/notices/libarchive-NOTICES').read(),
                             (packager.ROOT / LIBARCHIVE_NOTICES).read_bytes())
            link = archive.getmember('Synth1X/Synth1X.app/Contents/current')
            self.assertTrue(link.issym())
            self.assertEqual(link.linkname, 'MacOS/Synth1X')
            binary = archive.getmember('Synth1X/Synth1X.app/Contents/MacOS/Synth1X')
            self.assertEqual(binary.mode & 0o111, 0o111)
            self.assertIsNotNone(archive.getmember('Synth1X/dependencies.json'))
            self.assertEqual(archive.extractfile('Synth1X/INSTALL.md').read(),
                             (self.root / 'INSTALL.md').read_bytes())
            self.assertEqual(archive.extractfile('Synth1X/MIGRATION.md').read(),
                             (self.root / 'MIGRATION.md').read_bytes())
            self.assertEqual(archive.extractfile('Synth1X/migrate-synth2.sh').read(),
                             (self.root / 'tools/migrate-synth2.sh').read_bytes())

    @unittest.skipIf(os.name == 'nt', 'Unix executable modes require Unix')
    def test_macos_rejects_missing_or_inaccessible_extension(self):
        unit = self.macos_products()
        unit.chmod(0o644)
        for missing in (False, True):
            with self.subTest(missing=missing):
                if missing:
                    unit.unlink()
                with self.assertRaisesRegex(ValueError, 'inaccessible executable'):
                    packager.package(self.root, self.build, 'macos', self.manifest, self.output)
                self.assertFalse(any(self.output.iterdir()))

    def test_macos_rejects_stale_identities_or_versions(self):
        unit = self.macos_products()
        plist = unit.parents[1] / 'Info.plist'
        original = plistlib.loads(plist.read_bytes())
        for key, stale in [('CFBundleIdentifier', 'io.github.yasuyuki-baba.audiounit.Synth1X'),
                           ('CFBundleVersion', '1'), ('CFBundleShortVersionString', '0.2.8')]:
            with self.subTest(key=key):
                plist.write_bytes(plistlib.dumps({**original, key: stale}))
                with self.assertRaisesRegex(ValueError, key):
                    packager.package(self.root, self.build, 'macos', self.manifest, self.output)
        component, = original['NSExtension']['NSExtensionAttributes']['AudioComponents']
        component['subtype'] = 'S1X3'
        plist.write_bytes(plistlib.dumps(original))
        with self.assertRaisesRegex(ValueError, 'AUv3 instrument'):
            packager.package(self.root, self.build, 'macos', self.manifest, self.output)
        self.assertFalse(any(self.output.iterdir()))

    @unittest.skipIf(os.name == 'nt', 'Unix archive modes and symlinks require Unix')
    def test_linux_preserves_products_resources_modes_and_symlinks(self):
        self.binary('Synth1X.vst3/Contents/x86_64-linux/Synth1X.so')
        self.binary('Synth1X.clap')
        self.binary('Synth1X')
        resource = self.binary('Synth1X.clap.resources/fonts/editor.ttf')
        self.binary('Synth1X.resources/img/panel.png')
        (resource.parent / 'current.ttf').symlink_to('editor.ttf')
        self.binary('unrelated.so')
        result = packager.package(self.root, self.build, 'linux',
                                  self.manifest, self.output)
        self.assertEqual(result.name, 'Synth1X-linux.tar.gz')
        with tarfile.open(result) as archive:
            for name in ['Synth1X/Synth1X', 'Synth1X/Synth1X.clap',
                         'Synth1X/Synth1X.vst3/Contents/x86_64-linux/Synth1X.so']:
                self.assertEqual(archive.getmember(name).mode & 0o111, 0o111)
            link = archive.getmember('Synth1X/Synth1X.clap.resources/fonts/current.ttf')
            self.assertTrue(link.issym())
            self.assertEqual(link.linkname, 'editor.ttf')
            self.assertEqual(archive.extractfile('Synth1X/Synth1X.resources/img/panel.png').read(),
                             b'Self-authored binary placeholder')
            self.assertEqual(archive.extractfile('Synth1X/dependencies.json').read(),
                             self.manifest.read_bytes())
            self.assertIn('Synth1X/INSTALL.md', archive.getnames())
            self.assertEqual(archive.extractfile('Synth1X/MIGRATION.md').read(),
                             (self.root / 'MIGRATION.md').read_bytes())
            self.assertEqual(archive.extractfile('Synth1X/migrate-synth2.sh').read(),
                             (self.root / 'tools/migrate-synth2.sh').read_bytes())
            self.assertIn('Synth1X/notices/NanoVG-LICENSE.txt', archive.getnames())
            self.assertNotIn('Synth1X/notices/MetalNanoVG-LICENSE', archive.getnames())
            for name in MAC_NOTICES:
                self.assertNotIn('Synth1X/notices/' + name, archive.getnames())
            self.assertEqual(archive.extractfile('Synth1X/notices/libarchive-NOTICES').read(),
                             (packager.ROOT / LIBARCHIVE_NOTICES).read_bytes())
            self.assertNotIn('Synth1X/unrelated.so', archive.getnames())

    def test_linux_rejects_a_missing_or_wrong_architecture_bundle(self):
        self.binary('Synth1X.clap')
        self.binary('Synth1X')
        self.binary('Synth1X.vst3/Contents/MacOS/Synth1X')
        with self.assertRaisesRegex(ValueError, 'Missing native product'):
            packager.package(self.root, self.build, 'linux', self.manifest, self.output)
        self.assertFalse(self.output.exists())

    def test_partial_bundles_cannot_become_successful_candidates(self):
        self.binary('Synth1X.clap')
        self.binary('Synth1X.exe')
        self.binary('Synth1X.vst3/Contents/Resources/placeholder')
        with self.assertRaisesRegex(ValueError, 'Missing native product'):
            packager.package(self.root, self.build, 'windows', self.manifest, self.output)
        self.assertFalse(self.output.exists())


@unittest.skipUnless(shutil.which('git'), 'Git is required for local SDK fixtures')
class PinnedSDKPreparation(unittest.TestCase):
    def test_fresh_install_preserves_git_clean_crlf_and_rejects_edited_sdk(self):
        # No external checkout, network, user identity or signing key is needed.
        def git(path, *args):
            return subprocess.check_output(['git', '-C', str(path), *args],
                                           text=True, stderr=subprocess.PIPE).strip()

        def commit(path):
            git(path, 'add', '-A')
            git(path, '-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.invalid',
                '-c', 'commit.gpgsign=false', 'commit', '-qm', 'Self-authored fixture')

        with tempfile.TemporaryDirectory() as directory, patch.dict(os.environ, {
                'GIT_CONFIG_NOSYSTEM': '1', 'GIT_CONFIG_GLOBAL': os.devnull}):
            base = Path(directory)
            source = base / 'format-sdk'
            source.mkdir()
            git(source, 'init', '-q')
            (source / 'control.h').write_bytes(b'// Self-authored SDK fixture\n')
            commit(source)
            sdk = base / 'iplug2'
            sdk.mkdir()
            git(sdk, 'init', '-q')
            placeholder = sdk / 'Dependencies/IPlug/Example/readme.txt'
            placeholder.parent.mkdir(parents=True)
            (sdk / '.gitattributes').write_bytes(b'*.txt text=auto\n')
            placeholder.write_bytes(b'Self-authored scaffold\n')
            commit(sdk)
            git(sdk, 'config', 'core.autocrlf', 'true')
            placeholder.write_bytes(b'Self-authored scaffold\r\n')
            product = base / 'product'
            product.mkdir()
            git(product, 'init', '-q')
            revision = git(source, 'rev-parse', 'HEAD')
            lock = {'iplug2': {'revision': git(sdk, 'rev-parse', 'HEAD')},
                    'native_sdks': {'example': {'repository': source.as_uri(),
                        'revision': revision, 'path': 'Dependencies/IPlug/Example'}}}
            (product / 'dependencies.lock.json').write_text(json.dumps(lock))
            commit(product)
            manifest = base / 'manifest.json'
            result = sdk_setup.prepare(product, sdk / '..' / sdk.name, manifest)
            self.assertEqual(result['example']['revision'], revision)
            self.assertFalse(git(sdk, 'diff', '--name-only', 'HEAD'))
            sdk_setup.prepare(product, sdk, manifest)
            self.assertEqual((placeholder.parent / 'control.h').read_bytes(),
                             b'// Self-authored SDK fixture\n')
            (placeholder.parent / 'control.h').write_bytes(b'// Modified SDK\n')
            with self.assertRaisesRegex(ValueError, 'local changes'):
                sdk_setup.prepare(product, sdk, manifest)


if __name__ == '__main__':
    unittest.main()
