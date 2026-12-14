import struct
import sys

XMB_RATE_LABEL = 44100
ATRAC3_FORMAT = (
    b'fmt ' + struct.pack('<IHHIIHH', 32, 0x270, 2, XMB_RATE_LABEL, 16537, 384, 0)
    + b'\x0e\x00\x01\x00\x00\x10\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00'
)
OMA_HEADER_SIZE = 96
LOOP_START = 0x800


def find_chunk(riff, chunk_id):
    position = 12
    while position + 8 <= len(riff):
        size = struct.unpack_from('<I', riff, position + 4)[0]
        if riff[position:position + 4] == chunk_id:
            return position + 8, size
        position += 8 + size + (size & 1)
    raise SystemExit('xmb-at3: no %s chunk' % chunk_id.decode())


def relabel(source, target):
    wav = bytearray(open(source, 'rb').read())
    start, _ = find_chunk(wav, b'fmt ')
    struct.pack_into('<I', wav, start + 4, XMB_RATE_LABEL)
    open(target, 'wb').write(wav)


def loop_chunks(sample_count, looped):
    loop_length = (sample_count & ~0xfff) - 0x2000
    fact = b'fact' + struct.pack('<III', 8, loop_length, LOOP_START)
    if not looped:
        return fact
    loop = struct.pack('<IIIIII', 0, 0, LOOP_START, loop_length - 0x2801, 0, 0)
    sampler = struct.pack('<IIIIIIIII', 0, 0, 22676, 60, 0, 0, 0, 1, len(loop))
    return fact + b'smpl' + struct.pack('<I', len(sampler) + len(loop)) + sampler + loop


def software_chunk():
    name = b'ATRACDENC\0'
    info = b'INFOISFT' + struct.pack('<I', len(name)) + name
    return b'LIST' + struct.pack('<I', len(info)) + info


def wrap(oma_path, wav_path, target, looped=False):
    oma = open(oma_path, 'rb').read()
    if oma[:4] != b'EA3\x01':
        raise SystemExit('xmb-at3: %s is not an ATRAC3 OMA file' % oma_path)
    audio = oma[OMA_HEADER_SIZE:]
    wav = open(wav_path, 'rb').read()
    _, pcm_size = find_chunk(wav, b'data')
    data = b'data' + struct.pack('<I', len(audio)) + audio + b'\0' * (len(audio) & 1)
    body = b'WAVE' + ATRAC3_FORMAT + loop_chunks(pcm_size // 4, looped) + data + software_chunk()
    open(target, 'wb').write(b'RIFF' + struct.pack('<I', len(body)) + body)


if __name__ == '__main__':
    args = sys.argv[1:]
    looped = '--loop' in args
    args = [a for a in args if a != '--loop']
    if args[:1] == ['relabel'] and len(args) == 3 and not looped:
        relabel(*args[1:])
    elif args[:1] == ['wrap'] and len(args) == 4:
        wrap(*args[1:], looped=looped)
    else:
        raise SystemExit('usage: xmb-at3.py relabel IN.wav OUT.wav | wrap [--loop] IN.oma IN.wav OUT.AT3')
