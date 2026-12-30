"""Serve the local web build and fetch the two official ZIP banks on demand."""
import argparse
from functools import partial
from http.client import HTTPSConnection, HTTPException
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer


BANKS = {
    '/online-banks/factory_preset.zip': '/softsynth/factory_preset.zip',
    '/online-banks/rydsound.zip': '/softsynth/rydsound.zip',
}
LIMIT = 64 * 1024 * 1024


class Handler(SimpleHTTPRequestHandler):
    def do_GET(self):
        path = BANKS.get(self.path)
        if path is None:
            return super().do_GET()
        connection = HTTPSConnection('daichilab.sakura.ne.jp', timeout=15)
        try:
            connection.request('GET', path)
            response = connection.getresponse()
            if response.status != 200:
                raise ValueError(f'Publisher returned HTTP {response.status}')
            data = response.read(LIMIT + 1)
            if len(data) > LIMIT or not data.startswith(b'PK'):
                raise ValueError('Publisher did not return a supported ZIP')
        except (OSError, HTTPException, ValueError) as error:
            self.log_error('%s', error)
            self.send_error(502, 'Official ZIP unavailable')
            return
        finally:
            connection.close()
        self.send_response(200)
        self.send_header('Content-Type', 'application/zip')
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(data)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory')
    parser.add_argument('--port', type=int, default=18765)
    args = parser.parse_args()
    with ThreadingHTTPServer(('127.0.0.1', args.port), partial(Handler, directory=args.directory)) as server:
        server.serve_forever()