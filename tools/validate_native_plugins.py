#!/usr/bin/env python3
"""Run pinned external validators against the native release build."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
from urllib.request import urlopen
import zipfile

PLUGINVAL = 'https://github.com/Tracktion/pluginval/releases/download/v1.0.4'
CLAP_VALIDATOR = 'https://github.com/free-audio/clap-validator/releases/download/0.4.1'
PLUGINVAL_ASSETS = {
    'linux': ('pluginval_Linux.zip', 'pluginval',
              'c01c49d8063965c4c2dea8324468336768f5c9139e0b1caebde14c2400b55352'),
    'windows': ('pluginval_Windows.zip', 'pluginval.exe',
                'c08e61ce3b96db41636f8ec7e76f4c7e2c13ebdac7fa1b5a1f52b4f32ec715ab'),
    'macos': ('pluginval_macOS.zip', 'pluginval.app/Contents/MacOS/pluginval',
              '3c4c533bda0c5059eea3ddaea752d757ee2025041f0f47e6bcb0e87f6082b29f'),
}
CLAP_ASSETS = {
    'linux': ('clap-validator-0.4.1-127-g152b982-ubuntu-22.04.zip',
              'clap-validator-0.3.2-127-g152b982-ubuntu-22.04.tar.gz',
              '49edadcfb407ea0dd946ce418300e853fbd2660fa4b0d00e4f19ff8eef24ad90'),
    'windows': ('clap-validator-0.4.1-127-g152b982-windows.zip', 'clap-validator.exe',
                'd935c3af0a45c3911ea2e900f4aa5d6709dac82bb485f0c4ce28648ab2cd0c10'),
    'macos': ('clap-validator-0.4.1-127-g152b982-macos-15-aarch64.zip',
              'clap-validator-0.3.2-127-g152b982-macos-15-aarch64.tar.gz',
              '719a0248ea431718bb7c92c8a0b9a78afa0bb23d692cf452e80973fe8b89282d'),
}


def validator(release, asset, directory, archives):
    name, member, checksum = asset
    directory.mkdir()
    archive = directory / name
    if archives:
        shutil.copyfile(archives / name, archive)
    else:
        with urlopen(f'{release}/{name}', timeout=60) as response, archive.open('wb') as output:
            shutil.copyfileobj(response, output)
    with archive.open('rb') as downloaded:
        if hashlib.file_digest(downloaded, 'sha256').hexdigest() != checksum:
            raise ValueError(f'SHA-256 mismatch for {name}')
    with zipfile.ZipFile(archive) as zipped:
        zipped.extractall(directory)
    binary = directory / member
    if member.endswith('.tar.gz'):
        with tarfile.open(binary) as tar:
            tar.extract('clap-validator', directory, filter='data')
        binary = directory / 'clap-validator'
    binary.chmod(0o755)
    return binary


def validate_vst3(binary, plugin, logs):
    log = logs / 'pluginval.log'
    with log.open('wb') as output:
        result = subprocess.run([binary, '--strictness-level', '5', '--skip-gui-tests',
                                 '--validate', plugin], stdout=output, stderr=subprocess.STDOUT,
                                timeout=300)
    print(log.read_text(encoding='utf-8', errors='replace'), end='')
    return result.returncode == 0


def validate_clap(binary, plugin, logs):
    report = logs / 'clap-validator.json'
    log = logs / 'clap-validator.log'
    with report.open('wb') as output, log.open('wb') as diagnostics:
        result = subprocess.run([binary, 'validate', '--jobs', '2', '--json', '--hide-output',
                                 plugin], stdout=output, stderr=diagnostics, timeout=300)
    try:
        results = json.loads(report.read_text(encoding='utf-8'))['results']
    except (ValueError, KeyError):
        print(f'clap-validator did not produce a results report (exit {result.returncode}).')
        print(log.read_text(encoding='utf-8', errors='replace'), end='')
        return False
    counts = {}
    failures = []
    for entry in results:
        status = entry['status']['code']
        counts[status] = counts.get(status, 0) + 1
        if status == 'failed':
            failures.append(entry)
    print('clap-validator: ' + ', '.join(f'{value} {status}' for status, value in sorted(counts.items())))
    if failures:
        print(json.dumps(failures, indent=2))
    return result.returncode == 0 and bool(counts.get('success')) and not failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--platform', choices=PLUGINVAL_ASSETS, required=True)
    parser.add_argument('--archives', type=Path, help='Use local copies of the pinned release archives.')
    args = parser.parse_args()
    build = args.build.resolve()
    vst3 = build / 'out' / 'Synth1X.vst3'
    clap = build / 'out' / 'Synth1X.clap'
    for plugin in (vst3, clap):
        if not plugin.exists():
            parser.error(f'Missing built plugin: {plugin}')
    logs = build / 'plugin-validation'
    logs.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='synth1x-validators-') as path:
        directory = Path(path)
        pluginval = validator(PLUGINVAL, PLUGINVAL_ASSETS[args.platform],
                              directory / 'pluginval', args.archives)
        clap_validator = validator(CLAP_VALIDATOR, CLAP_ASSETS[args.platform],
                                  directory / 'clap-validator', args.archives)
        vst3_ok = validate_vst3(pluginval, vst3, logs)
        clap_ok = validate_clap(clap_validator, clap, logs)
    return 0 if vst3_ok and clap_ok else 1


if __name__ == '__main__':
    raise SystemExit(main())
