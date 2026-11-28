#!/usr/bin/env python3
"""Optional loopback callback for Spotify PKCE. No tokens or account data are stored."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit

PORT = 43819
PAGE = b'''<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>Matrix Studio | Spotify</title>
<style>body{font:18px system-ui;max-width:34em;margin:12vh auto;padding:1rem;line-height:1.5}button{font:inherit}</style>
<h1>Return to Matrix Studio</h1><p id="status">If your Music tab still asks for the return address, copy it below and paste it there.</p>
<button id="copy">Copy return address</button>
<script>
const url=location.href, state=new URL(url).searchParams.get('state');
document.getElementById('copy').onclick=async()=>{try{await navigator.clipboard.writeText(url);
document.getElementById('status').textContent='Copied. Paste it into the Music tab.';}catch{document.getElementById('status').textContent='Copy the address from the browser address bar.';}};
if(window.opener && state){
window.addEventListener('message',e=>{
 if(e.source!==window.opener || e.data?.type!=='matrix-spotify-request' || e.data.state!==state)return;
 if(!/^https?:$/.test(new URL(e.origin).protocol))return;
 e.source.postMessage({type:'matrix-spotify-callback',url},e.origin);
});
window.opener.postMessage({type:'matrix-spotify-ready'},'*');
}
</script></html>'''


class Callback(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass  # OAuth redirect query strings must stay out of access logs.

    def do_GET(self):
        if self.headers.get('Host') != f'127.0.0.1:{PORT}' or urlsplit(self.path).path != '/callback':
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', str(len(PAGE)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Referrer-Policy', 'no-referrer')
        self.send_header('X-Frame-Options', 'DENY')
        self.end_headers()
        self.wfile.write(PAGE)


if __name__ == '__main__':
    with ThreadingHTTPServer(('127.0.0.1', PORT), Callback) as server:
        print(f'Spotify callback ready at http://127.0.0.1:{PORT}/callback', flush=True)
        server.serve_forever()
