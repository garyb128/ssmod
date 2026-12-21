"""Extract the game's UI textures (textures/misc/*.dds in the pak files) to PNG.

    python tools/extract_textures.py "<game folder>" <output folder>

Pak format (P4CK): header = magic, directory offset, directory size, names size; directory
entries of 16 bytes = name offset (from the directory start), file offset, size, 0.
The DDS files are standard apart from the header size field (128, not 124) and empty flags.
Images are stored upside down; they are written as stored, and a replacement placed in
ssmod_textures\\misc\\<name>.png (or .dds) must be upside down too.
"""
import io, os, struct, sys
from PIL import Image

def entries(path):
    with open(path, 'rb') as f:
        magic, off, dsize, nsize = struct.unpack('<4sIII', f.read(16))
        if magic != b'P4CK':
            return
        f.seek(off)
        blob = f.read(dsize + nsize)
    for i in range(0, dsize, 16):
        name, offset, size, _ = struct.unpack_from('<IIII', blob, i)
        yield blob[name:blob.index(b'\0', name)].decode('latin1'), offset, size

game, out = sys.argv[1], sys.argv[2]
done = set()
for folder, _, files in os.walk(os.path.join(game, 'pak')):
    for file in files:
        path = os.path.join(folder, file)
        for name, offset, size in entries(path):
            if not name.startswith('textures/misc/') or name in done or size < 128:
                continue
            with open(path, 'rb') as f:
                f.seek(offset)
                data = bytearray(f.read(size))
            struct.pack_into('<II', data, 4, 124, 0x1007)
            target = os.path.join(out, name[len('textures/'):-4] + '.png')
            os.makedirs(os.path.dirname(target), exist_ok=True)
            Image.open(io.BytesIO(bytes(data))).convert('RGBA').save(target)
            done.add(name)
print(len(done), 'textures written to', out)
