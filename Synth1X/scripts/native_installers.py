"""Build installers from the same staged payload used by the native archives."""
from dataclasses import dataclass
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
from xml.etree import ElementTree

INSTALLER_NAMES = {
    'windows': 'Synth1X-windows-setup.exe',
    'macos': 'Synth1X-macos.dmg',
}

MAC_PRODUCTS = (
    ('app', 'Standalone app and AUv3', '/Applications'),
    ('vst3', 'VST3 plug-in', '/Library/Audio/Plug-Ins/VST3'),
    ('clap', 'CLAP plug-in', '/Library/Audio/Plug-Ins/CLAP'),
)
MAC_UNIT = Path('Contents/PlugIns/Synth1XUnit.appex')
APPLE = Path(__file__).resolve().parents[1] / 'apple'


@dataclass(frozen=True)
class MacSigning:
    keychain: Path
    application: str
    installer: str


def build_version(build):
    header = (build / 'generated/version/BuildVersion.h').read_text(encoding='utf-8')
    version = re.search(r'^#define SYNTH1X_VERSION_STR "([0-9A-Za-z.-]+)"$', header, re.MULTILINE)
    file_version = re.search(r'^#define SYNTH1X_FILE_VERSION (\d+,\d+,\d+,\d+)$', header, re.MULTILINE)
    if version is None or file_version is None:
        raise ValueError('Missing product version in the CMake build tree')
    return version[1], file_version[1].replace(',', '.')


def check_macos_products(payload, build):
    # A stale standalone app has the same filename but a different ID and no AUv3.
    _, file_version = build_version(build)
    version = file_version.rsplit('.', 1)[0]
    app_id = 'io.github.yasuyuki-baba.Synth1X'
    app = payload / 'Synth1X.app'
    unit = app / MAC_UNIT
    for bundle, identifier, executable, kind in (
        (app, app_id, 'Synth1X', 'APPL'),
        (unit, app_id + '.AUv3', 'Synth1XUnit', 'XPC!'),
        (payload / 'Synth1X.vst3', 'io.github.yasuyuki-baba.vst3.Synth1X', 'Synth1X', 'BNDL'),
        (payload / 'Synth1X.clap', 'io.github.yasuyuki-baba.clap.Synth1X', 'Synth1X', 'BNDL'),
    ):
        binary = bundle / 'Contents/MacOS' / executable
        if (not binary.is_file() or binary.is_symlink() or not binary.stat().st_size
                or (os.name == 'posix' and binary.stat().st_mode & 0o005 != 0o005)):
            raise ValueError(f'Missing or inaccessible executable: {binary}')
        for folder in binary.parents:
            if folder == payload:
                break
            if folder.is_symlink() or (os.name == 'posix' and folder.stat().st_mode & 0o005 != 0o005):
                raise ValueError(f'Inaccessible bundle directory: {folder}')
        info = plistlib.loads((bundle / 'Contents/Info.plist').read_bytes())
        expected = dict(CFBundleIdentifier=identifier, CFBundleExecutable=executable,
                        CFBundlePackageType=kind, CFBundleShortVersionString=version,
                        CFBundleVersion=version)
        for key, value in expected.items():
            if info.get(key) != value:
                raise ValueError(f'Expected {key} {value} in {bundle}')
        if bundle == unit:
            extension = info.get('NSExtension', {})
            components = extension.get('NSExtensionAttributes', {}).get('AudioComponents', [])
            major, minor, patch = map(int, version.split('.'))
            # The Mac AUv3 keeps the registered desktop subtype. iOS uses S1X3.
            instrument = dict(type='aumu', subtype='Sy1X', manufacturer='BABA',
                              version=(major << 16) | (minor << 8) | patch)
            if (extension.get('NSExtensionPointIdentifier') != 'com.apple.AudioUnit-UI'
                    or extension.get('NSExtensionPrincipalClass') != 'Synth1XViewController'
                    or len(components) != 1
                    or any(components[0].get(k) != v for k, v in instrument.items())):
                raise ValueError(f'Incorrect AUv3 instrument registration in {bundle}')


def build_installer(root, build, platform, payload, output, *, mac_signing=None):
    if (platform, sys.platform) not in (('windows', 'win32'), ('macos', 'darwin')):
        raise ValueError('Build the Windows or macOS installer on its native platform')

    version, file_version = build_version(build)
    destination = output / INSTALLER_NAMES[platform]
    if platform == 'windows':
        iscc = shutil.which('ISCC.exe') or Path(os.environ['ProgramFiles(x86)']) / 'Inno Setup 6/ISCC.exe'
        subprocess.run([iscc, f'/DProductVersion={version}',
                        f'/DFileVersion={file_version}',
                        f'/DPayloadDir={payload}', f'/DPackageDir={output}',
                        root / 'Synth1X/installer/Synth1X.iss'], check=True)
    else:
        build_macos_installer(payload, destination, version,
                              file_version.rsplit('.', 1)[0],
                              signing=mac_signing)

    if not destination.is_file() or destination.stat().st_size == 0:
        raise ValueError(f'Missing installer: {destination}')
    return destination


def sign_macos_bundle(bundle, signing, entitlements=None):
    options = ['--entitlements', APPLE / entitlements] if entitlements else []
    subprocess.run(['codesign', '--force', '--timestamp', '--options', 'runtime',
                    '--keychain', signing.keychain, '--sign', signing.application, *options, bundle],
                   check=True)
    subprocess.run(['codesign', '--verify', '--deep', '--strict', '--verbose=2', bundle],
                   check=True)
    if not (bundle / 'Contents/_CodeSignature/CodeResources').stat().st_mode & 0o004:
        raise ValueError(f'Packaged code signature is not readable by regular users: {bundle}')


def build_macos_installer(payload, destination, version, package_version, *, signing=None):
    # Public packages must not inherit the private signing shell's umask.
    # The temporary keychain stays inside its own private directory.
    previous_umask = os.umask(0o022)
    try:
        _build_macos_installer(payload, destination, version, package_version, signing=signing)
    finally:
        os.umask(previous_umask)


def _build_macos_installer(payload, destination, version, package_version, *, signing):
    work = destination.parent / 'macos-installer'
    packages = work / 'components'
    image = work / 'image'
    packages.mkdir(parents=True)
    image.mkdir()

    distribution = ElementTree.Element('installer-gui-script', {'minSpecVersion': '2'})
    ElementTree.SubElement(distribution, 'title').text = f'Synth1X {version}'
    ElementTree.SubElement(distribution, 'options', {
        'customize': 'allow', 'require-scripts': 'false', 'hostArchitectures': 'arm64'})
    ElementTree.SubElement(distribution, 'domains', {
        'enable_anywhere': 'false', 'enable_currentUserHome': 'false', 'enable_localSystem': 'true'})
    outline = ElementTree.SubElement(distribution, 'choices-outline')

    for suffix, title, location in MAC_PRODUCTS:
        name = f'Synth1X.{suffix}'
        identifier = f'io.github.yasuyuki-baba.synth1x.installer.{suffix}'
        component = work / suffix
        component.mkdir()
        bundle_path = component / name
        shutil.copytree(payload / name, bundle_path, symlinks=True)
        if signing:
            if suffix == 'app':
                # The outer signature seals the already signed extension.
                sign_macos_bundle(bundle_path / MAC_UNIT, signing, 'Synth1XUnit.entitlements')
                sign_macos_bundle(bundle_path, signing, 'Sandbox.entitlements')
            else:
                sign_macos_bundle(bundle_path, signing)
        if os.name == 'posix' and component.stat().st_mode & 0o005 != 0o005:
            raise ValueError(f'Installer root is not accessible to regular users: {name}')
        plist = work / f'{suffix}.plist'
        subprocess.run(['pkgbuild', '--analyze', '--root', component, plist], check=True)
        with plist.open('rb') as stream:
            bundles = plistlib.load(stream)
        for bundle in bundles:
            bundle['BundleIsRelocatable'] = False
            bundle['BundleOverwriteAction'] = 'upgrade'
            if suffix == 'app':
                # The legacy standalone at the same path had a different bundle ID.
                bundle['BundleHasStrictIdentifier'] = False
        with plist.open('wb') as stream:
            plistlib.dump(bundles, stream)

        package = packages / f'{suffix}.pkg'
        subprocess.run(['pkgbuild', '--root', component, '--component-plist', plist,
                        '--identifier', identifier, '--version', package_version,
                        '--install-location', location, package], check=True)
        ElementTree.SubElement(outline, 'line', {'choice': suffix})
        choice = ElementTree.SubElement(distribution, 'choice', {
            'id': suffix, 'title': title,
            'start_selected': 'true'})
        ElementTree.SubElement(choice, 'pkg-ref', {'id': identifier})
        ElementTree.SubElement(distribution, 'pkg-ref', {
            'id': identifier, 'version': package_version}).text = package.name

    xml = work / 'distribution.xml'
    ElementTree.ElementTree(distribution).write(xml, encoding='utf-8', xml_declaration=True)
    installer = image / 'Synth1X.pkg'
    productbuild = ['productbuild', '--distribution', xml, '--package-path', packages]
    if signing:
        productbuild += ['--sign', signing.installer, '--keychain', signing.keychain,
                         '--timestamp']
    subprocess.run([*productbuild, installer], check=True)
    if signing:
        subprocess.run(['pkgutil', '--check-signature', installer], check=True)
    for name in ('LICENSE', 'README.txt', 'INSTALL.md', 'MIGRATION.md',
                 'migrate-synth2.sh', 'dependencies.json'):
        shutil.copy2(payload / name, image / name)
    shutil.copytree(payload / 'notices', image / 'notices')
    subprocess.run(['hdiutil', 'create', '-srcfolder', image, '-format', 'UDZO',
                    '-volname', 'Synth1X', destination], check=True)
    if signing:
        subprocess.run(['codesign', '--timestamp', '--keychain', signing.keychain,
                        '--sign', signing.application, destination], check=True)
        subprocess.run(['codesign', '--verify', '--verbose=2', destination], check=True)
    subprocess.run(['hdiutil', 'verify', destination], check=True)
