"""Serves the browser build on this computer: python tools/serve_web.py [folder] [port]

The game draws with several threads; a browser only gives a page threads when it is
"cross-origin isolated", which needs two response headers a plain file server doesn't
send. This one sends them (and the right type for .wasm). Then open http://localhost:8080
"""
import http.server, os, sys

folder = sys.argv[1] if len(sys.argv) > 1 else 'site'
port = int(sys.argv[2]) if len(sys.argv) > 2 else 8080


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      '.wasm': 'application/wasm', '.js': 'text/javascript'}

    def end_headers(self):
        self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
        self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        self.send_header('Cache-Control', 'no-cache')
        super().end_headers()


os.chdir(folder)
print(f'Raster FPS: http://localhost:{port}  (serving {os.getcwd()})')
http.server.ThreadingHTTPServer(('127.0.0.1', port), Handler).serve_forever()
