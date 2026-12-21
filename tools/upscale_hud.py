"""Upscale the HUD/UI textures 4x with a ComfyUI upscale model and write them where the mod
loads replacements from. Run with ComfyUI's Python (needs torch and spandrel):

    D:\\AI\\envs\\comfy\\python.exe tools/upscale_hud.py <extracted folder> <game folder>\\ssmod_textures

<extracted folder> is the output of extract_textures.py. Colour and alpha are upscaled
separately; soft gradients (glows) are resized smoothly instead, since the model turns the
4-bit alpha steps of DXT3 into hard bands. Files stay upside down, as the game stores them.
"""
import fnmatch, os, sys
import numpy as np, torch
from PIL import Image, ImageFilter
from spandrel import ModelLoader

MODEL = 'D:/AI/ComfyUI/models/upscale_models/4x-PBRify_UpscalerV4.safetensors'
PATTERNS = ['hud*', 'inv_*', 'ammo_*', 'g2health*', 'g2stamina*', 'g2telekinesis*', 'g2guntarget*', 'g2sniper*',
            'crosshair_*', 'digital*', 'bud_*', 'psiinner', 'psiouter', 'amountbar', 'frame*', 'g2camera*', 'cam_*',
            'quarterinnerwhite', 'scopeedge', 'scrollarrow', 'pagebar', 'keycard', 'goggles', 'pda/*', 'igmtex',
            'console*', 'g2console*', 'medfacconsoles/*', 'zenerconsole/*', 'pipeline_console/*', 'nse_tv/*',
            'music', 'sound', 'profile', 'newplayer', 'screen', 'star', 'back1', 'game2maparea', 'dot8x8', 'aaline']
SOFT = ['g2healthpsifade', 'g2snipershadow', 'g2sniperscreen', 'hudpain', 'pda/background2', 'aaline', 'dot8x8',
        'g2scanlines', 'psiinner', 'psiouter', 'quarterinnerwhite']

model = ModelLoader().load_from_file(MODEL).cuda().eval()

def run(rgb):
    pad = 8
    x = np.pad(rgb, ((pad, pad), (pad, pad), (0, 0)), mode='edge')
    with torch.no_grad():
        y = model(torch.from_numpy(x).permute(2, 0, 1)[None].float().cuda())[0].permute(1, 2, 0).clamp(0, 1).cpu().numpy()
    return y[pad * 4:-pad * 4, pad * 4:-pad * 4]

def bleed(rgb, alpha):  # give fully transparent pixels the colour of their neighbours
    rgb = rgb.copy(); known = alpha > 0.02
    for _ in range(12):
        if known.all(): break
        acc = np.zeros_like(rgb); n = np.zeros(alpha.shape, np.float32)
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            k = np.roll(known, (dy, dx), (0, 1)); acc += np.roll(rgb, (dy, dx), (0, 1)) * k[..., None]; n += k
        new = ~known & (n > 0)
        rgb[new] = acc[new] / n[new][:, None]; known |= new
    return rgb

def smooth(im):
    return im.resize((im.width * 4, im.height * 4), Image.BICUBIC).filter(ImageFilter.GaussianBlur(2))

def upscale(im, soft):
    if soft: return smooth(im)
    a = np.asarray(im).astype(np.float32) / 255
    rgb, alpha = a[..., :3], a[..., 3]
    flat = rgb.reshape(-1, 3)
    if (flat == flat[0]).all(): out_rgb = np.broadcast_to(flat[0], (rgb.shape[0] * 4, rgb.shape[1] * 4, 3))
    else: out_rgb = run(bleed(rgb, alpha))
    if alpha.min() >= 1: out_a = np.ones(out_rgb.shape[:2], np.float32)
    else:
        out_a = run(np.repeat(alpha[..., None], 3, 2)).mean(2)
        peak = np.percentile(out_a, 99.5)
        if alpha.max() < 0.98 and peak > 0: out_a = np.clip(out_a * alpha.max() / peak, 0, 1)  # keep faint strokes faint
    return Image.fromarray((np.dstack([out_rgb, out_a]) * 255 + 0.5).astype(np.uint8), 'RGBA')

src, dst = os.path.join(sys.argv[1], 'misc'), os.path.join(sys.argv[2], 'misc')
count = 0
for folder, _, files in os.walk(src):
    for file in files:
        name = os.path.relpath(os.path.join(folder, file), src).replace('\\', '/')[:-4]
        if not any(fnmatch.fnmatch(name.lower(), p) for p in PATTERNS): continue
        im = Image.open(os.path.join(folder, file)).convert('RGBA')
        if max(im.size) > 256: continue
        out = os.path.join(dst, name + '.png')
        os.makedirs(os.path.dirname(out), exist_ok=True)
        upscale(im, name.lower() in SOFT).save(out)
        count += 1
print(count, 'textures written to', dst)
