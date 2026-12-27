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
    ('app', 'Standalone application', '/Applications'),
    ('vst3', 'VST3 plug-in', '/Library/Audio/Plug-Ins/VST3'),
    ('clap', 'CLAP plug-in', '/Library/Audio/Plug-Ins/CLAP'),
    ('component', 'Audio Unit (AUv2) plug-in', '/Library/Audio/Plug-Ins/Components'),
)


@dataclass(frozen=True)
class MacSigning:
    keychain: Path
    application: str
    installer: str


def build_installer(root, build, platform, payload, output, *, mac_signing=None):
    if (platform, sys.platform) not in (('windows', 'win32'), ('macos', 'darwin')):
        raise ValueError('Build the Windows or macOS installer on its native platform')

    header = (build / 'generated/version/BuildVersion.h').read_text(encoding='utf-8')
    version = re.search(r'^#define SYNTH1X_VERSION_STR "([0-9A-Za-z.-]+)"$', header, re.MULTILINE)
    file_version = re.search(r'^#define SYNTH1X_FILE_VERSION (\d+,\d+,\d+,\d+)$', header, re.MULTILINE)
    if version is None or file_version is None:
        raise ValueError('Missing product version in the CMake build tree')

    destination = output / INSTALLER_NAMES[platform]
    if platform == 'windows':
        iscc = shutil.which('ISCC.exe') or Path(os.environ['ProgramFiles(x86)']) / 'Inno Setup 6/ISCC.exe'
        subprocess.run([iscc, f'/DProductVersion={version[1]}',
                        f'/DFileVersion={file_version[1].replace(",", ".")}',
                        f'/DPayloadDir={payload}', f'/DPackageDir={output}',
                        root / 'Synth1X/installer/Synth1X.iss'], check=True)
    else:
        build_macos_installer(payload, destination, version[1],
                              file_version[1].rsplit(',', 1)[0].replace(',', '.'),
                              signing=mac_signing)

    if not destination.is_file() or destination.stat().st_size == 0:
        raise ValueError(f'Missing installer: {destination}')
    return destination


def sign_macos_bundle(bundle, signing):
    subprocess.run(['codesign', '--force', '--timestamp', '--options', 'runtime',
                    '--keychain', signing.keychain, '--sign', signing.application, bundle],
                   check=True)
    subprocess.run(['codesign', '--verify', '--deep', '--strict', '--verbose=2', bundle],
                   check=True)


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
            sign_macos_bundle(bundle_path, signing)
            resources = bundle_path / 'Contents/_CodeSignature/CodeResources'
            if not resources.stat().st_mode & 0o004:
                raise ValueError(f'Packaged code signature is not readable by regular users: {name}')
        if component.stat().st_mode & 0o005 != 0o005:
            raise ValueError(f'Installer root is not accessible to regular users: {name}')
        plist = work / f'{suffix}.plist'
        subprocess.run(['pkgbuild', '--analyze', '--root', component, plist], check=True)
        with plist.open('rb') as stream:
            bundles = plistlib.load(stream)
        for bundle in bundles:
            bundle['BundleIsRelocatable'] = False
            bundle['BundleOverwriteAction'] = 'upgrade'
        with plist.open('wb') as stream:
            plistlib.dump(bundles, stream)

        package = packages / f'{suffix}.pkg'
        subprocess.run(['pkgbuild', '--root', component, '--component-plist', plist,
                        '--identifier', identifier, '--version', package_version,
                        '--install-location', location, package], check=True)
        ElementTree.SubElement(outline, 'line', {'choice': suffix})
        choice = ElementTree.SubElement(distribution, 'choice', {
            'id': suffix, 'title': title,
            'start_selected': 'false' if suffix == 'app' else 'true'})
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
    if signing:
        (image / 'README.txt').write_text(
            'Synth1X Developer ID installer candidate\n\n'
            'Open Synth1X.pkg to choose the formats to install.\n'
            'The unsigned-build steps in INSTALL.md are for other downloads.\n'
            'See MIGRATION.md for upgrades and LICENSE and notices for terms.\n',
            encoding='utf-8')
    subprocess.run(['hdiutil', 'create', '-srcfolder', image, '-format', 'UDZO',
                    '-volname', 'Synth1X', destination], check=True)
    if signing:
        subprocess.run(['codesign', '--timestamp', '--keychain', signing.keychain,
                        '--sign', signing.application, destination], check=True)
        subprocess.run(['codesign', '--verify', '--verbose=2', destination], check=True)
    subprocess.run(['hdiutil', 'verify', destination], check=True)
