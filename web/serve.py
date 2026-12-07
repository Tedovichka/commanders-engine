#!/usr/bin/env python3
# A web server for tests of the browser port on this machine only: it serves build/web/page (the page and
# the engine) on 127.0.0.1, with the type of WebAssembly. With --game it also serves a folder of the game
# from this disk under /devdata/, with ranges, so that the page opened with ?dev takes it instead of a
# folder picked by hand; the files go from this disk to the browser of this machine and nowhere else.
# With --patch it serves a folder of the archives of the Community Patch under /devpatch/, with the
# index that the page takes with ?mod=devpatch/index.json.
#   web/serve.py [--port 8700] [--game <work folder>/game] [--patch .../CommandersOnlinePatch] [--build build/web-log]
import argparse
import http.server
import json
import os
import re
import sys
import urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PAGE = os.path.join(ROOT, 'build', 'web', 'page')

# What the page takes of a folder of the game: archives, and the folders Data and Maps.
GAME_FILE = re.compile(r'(\.big$)|(^|/)(data|maps)/', re.IGNORECASE)
SKIPPED_FOLDER = re.compile(r'^(movies|mss|manuals|redistinstallers|_commonredist|steamapps|support)$', re.IGNORECASE)


class Handler(http.server.SimpleHTTPRequestHandler):
	game = None
	patch = None
	extensions_map = dict(http.server.SimpleHTTPRequestHandler.extensions_map, **{
		'.wasm': 'application/wasm',
		'.js': 'text/javascript',
		'.mjs': 'text/javascript',
	})

	def __init__(self, *args, **kwargs):
		super().__init__(*args, directory=PAGE, **kwargs)

	def end_headers(self):
		self.send_header('Cache-Control', 'no-store')
		super().end_headers()

	def log_message(self, format, *args):
		if not self.path.startswith('/devdata/'):
			super().log_message(format, *args)

	def do_HEAD(self):
		if self.path.startswith('/devdata/'):
			return self.dev_data(self.game, '/devdata/', head=True)
		if self.path.startswith('/devpatch/'):
			return self.dev_data(self.patch, '/devpatch/', head=True)
		return super().do_HEAD()

	def do_GET(self):
		if self.path.startswith('/devdata/'):
			return self.dev_data(self.game, '/devdata/', head=False)
		if self.path.startswith('/devpatch/'):
			return self.dev_data(self.patch, '/devpatch/', head=False)
		return super().do_GET()

	def dev_data(self, folder, prefix, head):
		if folder is None:
			return self.send_error(404)
		rest = urllib.parse.unquote(urllib.parse.urlparse(self.path).path[len(prefix):])
		if rest == 'index.json':
			if folder == self.game:
				index = {'files': self.list_game()}
			else:
				index = {'archives': sorted(n for n in os.listdir(folder) if re.search(r'\.(big|copatch)$', n, re.IGNORECASE))}
			return self.send_bytes(json.dumps(index).encode(), 'application/json', head)
		path = os.path.realpath(os.path.join(folder, rest))
		if not path.startswith(folder + os.sep) or not os.path.isfile(path):
			return self.send_error(404)
		size = os.path.getsize(path)
		start, end = 0, size - 1
		ranged = self.headers.get('Range')
		match = re.match(r'bytes=(\d+)-(\d*)$', ranged or '')
		if match:
			start = int(match.group(1))
			end = min(int(match.group(2)) if match.group(2) else size - 1, size - 1)
			self.send_response(206)
			self.send_header('Content-Range', 'bytes %d-%d/%d' % (start, end, size))
		else:
			self.send_response(200)
		self.send_header('Content-Type', 'application/octet-stream')
		self.send_header('Accept-Ranges', 'bytes')
		self.send_header('Content-Length', str(end - start + 1))
		self.end_headers()
		if head:
			return
		with open(path, 'rb') as f:
			f.seek(start)
			left = end - start + 1
			while left > 0:
				chunk = f.read(min(left, 1 << 20))
				if not chunk:
					break
				self.wfile.write(chunk)
				left -= len(chunk)

	def list_game(self):
		files = []
		for root, dirs, names in os.walk(self.game):
			relative = os.path.relpath(root, self.game)
			depth = 0 if relative == '.' else relative.count(os.sep) + 1
			dirs[:] = [d for d in dirs if depth < 4 and not SKIPPED_FOLDER.match(d)]
			for name in names:
				path = name if relative == '.' else os.path.join(relative, name).replace(os.sep, '/')
				if GAME_FILE.search(path):
					files.append({'path': path, 'size': os.path.getsize(os.path.join(root, name))})
		return files

	def send_bytes(self, data, kind, head):
		self.send_response(200)
		self.send_header('Content-Type', kind)
		self.send_header('Content-Length', str(len(data)))
		self.end_headers()
		if not head:
			self.wfile.write(data)


def main():
	parser = argparse.ArgumentParser(description=__doc__)
	parser.add_argument('--port', type=int, default=8700)
	parser.add_argument('--game', help='a folder of the game on this machine, for the page opened with ?dev')
	parser.add_argument('--patch', help='a folder of the archives of the Community Patch, for ?mod=devpatch/index.json')
	parser.add_argument('--build', default='build/web', help='the build folder whose page to serve')
	options = parser.parse_args()
	global PAGE
	PAGE = os.path.join(ROOT, options.build, 'page')
	if not 8700 <= options.port <= 8799:
		sys.exit('The browser port tests on the ports 8700-8799.')
	if options.game:
		Handler.game = os.path.realpath(os.path.expanduser(options.game))
	if options.patch:
		Handler.patch = os.path.realpath(os.path.expanduser(options.patch))
	server = http.server.ThreadingHTTPServer(('127.0.0.1', options.port), Handler)
	print('http://localhost:%d/  (page: %s%s)' % (options.port, PAGE, ', game: ' + Handler.game if Handler.game else ''), flush=True)
	server.serve_forever()


if __name__ == '__main__':
	main()
