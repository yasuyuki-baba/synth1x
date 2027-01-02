#!/usr/bin/env python3
"""Package the exact native products, retaining Unix executable modes, resources and symlinks."""
import argparse
import json
from pathlib import Path
import shutil
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
PRODUCTS = {
    'linux': ['Synth1X.vst3', 'Synth1X.clap', 'Synth1X'],
    'windows': ['Synth1X.vst3', 'Synth1X.clap', 'Synth1X.exe'],
    'macos': ['Synth1X.vst3', 'Synth1X.clap', 'Synth1X.app'],
}


def package(root, build, platform, manifest, output, *, installer=False, mac_signing=None):
    if mac_signing and (platform != 'macos' or not installer):
        raise ValueError('Developer ID signing requires a macOS installer')
    installer_path = None
    if installer:
        from native_installers import INSTALLER_NAMES, build_installer
        if platform not in INSTALLER_NAMES:
            raise ValueError(f'Installers are unavailable for {platform}')
        installer_path = output / INSTALLER_NAMES[platform]
        if installer_path.exists():
            raise ValueError('Refusing to replace an existing native installer')
    products = [build / 'out' / name for name in PRODUCTS[platform]]
    if platform != 'macos':
        bundle_binary = 'x86_64-linux/Synth1X.so' if platform == 'linux' else 'x86_64-win/Synth1X.vst3'
        for path in products:
            binary = path / 'Contents' / bundle_binary if path.is_dir() else path
            if not binary.is_file() or binary.stat().st_size == 0:
                raise ValueError(f'Missing native product: {path}')
    metadata = json.loads(manifest.read_text())
    if not metadata.get('product_commit') or not metadata.get('iplug2'):
        raise ValueError('Dependency manifest lacks product/SDK identities')
    output.mkdir(parents=True, exist_ok=True)
    suffix = '.zip' if platform == 'windows' else '.tar.gz'
    archive = output / ('Synth1X-' + platform + suffix)
    if archive.exists():
        raise ValueError('Refusing to replace an existing native package')
    with tempfile.TemporaryDirectory() as temporary:
        staging = Path(temporary) / 'Synth1X'
        staging.mkdir()
        for path in products:
            destination = staging / path.name
            if path.is_dir():
                shutil.copytree(path, destination, symlinks=True)
            else:
                shutil.copy2(path, destination)
                resources = path.with_name(path.name + '.resources')
                if platform == 'linux' and resources.is_dir():
                    shutil.copytree(resources, staging / resources.name, symlinks=True)
        shutil.copy2(manifest, staging / 'dependencies.json')
        shutil.copy2(root / 'LICENSE', staging / 'LICENSE')
        shutil.copy2(root / 'INSTALL.md', staging / 'INSTALL.md')
        shutil.copy2(root / 'MIGRATION.md', staging / 'MIGRATION.md')
        migration_script = 'migrate-synth2.ps1' if platform == 'windows' else 'migrate-synth2.sh'
        shutil.copy2(root / 'tools' / migration_script, staging / migration_script)
        # Keep this list aligned with the linked SDKs, not the checkout's samples and extras.
        notices = [
            ('third_party/miniz/LICENSE', 'notices/miniz-LICENSE'),
            ('third_party/libarchive/COPYING', 'notices/libarchive-COPYING'),
            ('third_party/libarchive/NOTICES', 'notices/libarchive-NOTICES'),
            ('third_party/xz/COPYING', 'notices/xz-COPYING'),
            ('third_party/xz/COPYING.0BSD', 'notices/xz-COPYING.0BSD'),
            ('third_party/tinyxml2/LICENSE', 'notices/tinyxml2-LICENSE'),
            ('Synth1X/resources/IPLUG2-LICENSE.txt', 'notices/iPlug2-LICENSE.txt'),
            ('Synth1X/resources/fonts/LICENSE.txt', 'notices/fonts-LICENSE.txt'),
            ('modules/iPlug2/Dependencies/IPlug/VST3_SDK/LICENSE.txt', 'notices/VST3-LICENSE.txt'),
            ('modules/iPlug2/Dependencies/IPlug/CLAP_SDK/LICENSE', 'notices/CLAP-LICENSE'),
            ('modules/iPlug2/Dependencies/IPlug/CLAP_HELPERS/LICENSE', 'notices/CLAP-helpers-LICENSE'),
            ('modules/iPlug2/Dependencies/IGraphics/NanoVG/LICENSE.txt', 'notices/NanoVG-LICENSE.txt'),
            ('modules/iPlug2/Dependencies/IGraphics/NanoSVG/LICENSE.txt', 'notices/NanoSVG-LICENSE.txt'),
        ]
        if platform == 'macos':
            notices.extend([
                ('modules/iPlug2/Dependencies/IGraphics/MetalNanoVG/LICENSE', 'notices/MetalNanoVG-LICENSE'),
                ('Synth1X/resources/RED-SWEATER-LICENSE.txt', 'notices/Red-Sweater-LICENSE.txt'),
            ])
        else:
            notices.extend([
                ('Synth1X/resources/RTMIDI-LICENSE.txt', 'notices/RtMidi-LICENSE.txt'),
                ('modules/iPlug2/Dependencies/IPlug/RTAudio/LICENSE', 'notices/RtAudio-LICENSE'),
            ])
        (staging / 'notices').mkdir()
        for source, destination in notices:
            shutil.copy2(root / source, staging / destination)
        # Keep the source link and attributions in both the DMG and the archive.
        if platform == 'macos':
            instructions = (
                'Open Synth1X.pkg on the signed disk image to choose the formats to install.\n'
                'The separate .tar.gz archive has no Developer ID signature.\n'
                if mac_signing else 'This development package has no Developer ID signature.\n')
            instructions += ('Upgrading from AUv2? Read MIGRATION.md before registering AUv3.\n'
                             'Open Synth1X.app once and keep it installed to use its AUv3 instrument.\n')
        else:
            instructions = 'These unsigned binaries have not been certified for DAW or device use.\n'
        (staging / 'README.txt').write_text(
            'Synth1X native package\n\n'
            f'{instructions}'
            'Installation and unsigned-build instructions are in INSTALL.md.\n'
            'Upgrade instructions are in MIGRATION.md.\n'
            'Build identity and SDK revisions are in dependencies.json.\n'
            'Source: https://github.com/yasuyuki-baba/synth1x/tree/'
            + metadata['product_commit'] + '\n'
            'See LICENSE and notices for the applicable source/component terms.\n'
            'Synth1X uses iPlug2 and the WDL library from Cockos Incorporated.\n'
            'Liberation Sans and Liberation Mono use the SIL Open Font License 1.1.\n'
            'See notices/fonts-LICENSE.txt for the font copyrights and license.\n')
        if platform == 'macos':
            from native_installers import check_macos_products
            # The build and signing shell may use a private umask. Set public
            # modes only on the distribution copies and never follow symlinks.
            staging.chmod(0o755)
            for item in staging.rglob('*'):
                if not item.is_symlink():
                    item.chmod(0o755 if item.is_dir() or item.stat().st_mode & 0o100 else 0o644)
            check_macos_products(staging, build)
        if installer:
            candidate = build_installer(root, build, platform, staging, Path(temporary),
                                        mac_signing=mac_signing)
        staged_archive = Path(temporary) / archive.name
        if platform != 'windows':
            with tarfile.open(staged_archive, 'w:gz', dereference=False) as result:
                result.add(staging, arcname='Synth1X')
        else:
            with zipfile.ZipFile(staged_archive, 'w', zipfile.ZIP_DEFLATED) as result:
                for path in sorted(staging.rglob('*')):
                    if path.is_file():
                        result.write(path, path.relative_to(staging.parent))
        shutil.move(staged_archive, archive)
        if installer_path is not None:
            shutil.move(candidate, installer_path)
    return archive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--platform', choices=PRODUCTS, required=True)
    parser.add_argument('--manifest', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--installer', action='store_true',
                        help='also build a Windows installer or macOS disk image')
    parser.add_argument('--macos-keychain', type=Path)
    parser.add_argument('--macos-application-identity')
    parser.add_argument('--macos-installer-identity')
    args = parser.parse_args()
    signing_args = (args.macos_keychain, args.macos_application_identity,
                    args.macos_installer_identity)
    mac_signing = None
    if any(signing_args):
        if not all(signing_args) or args.platform != 'macos' or not args.installer:
            parser.error('All three macOS signing options require --platform macos --installer')
        from native_installers import MacSigning
        mac_signing = MacSigning(*signing_args)
    print(package(ROOT, args.build.resolve(), args.platform,
                  args.manifest.resolve(), args.output.resolve(), installer=args.installer,
                  mac_signing=mac_signing))


if __name__ == '__main__':
    main()
