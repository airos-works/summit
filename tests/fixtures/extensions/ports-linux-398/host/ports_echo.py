#!/usr/bin/env python3
# A native messaging host for the fixture: answers each message with
# {"echo": message, "argv": arguments, "count": n}; {"quit": true} ends it.
import json, struct, sys

count = 0
while True:
    header = sys.stdin.buffer.read(4)
    if len(header) < 4:
        break
    message = json.loads(sys.stdin.buffer.read(struct.unpack('=I', header)[0]))
    count += 1
    if isinstance(message, dict) and message.get('quit'):
        break
    data = json.dumps({'echo': message, 'argv': sys.argv[1:], 'count': count}).encode()
    sys.stdout.buffer.write(struct.pack('=I', len(data)) + data)
    sys.stdout.buffer.flush()
