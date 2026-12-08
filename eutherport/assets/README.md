# Original EutherPort presentation assets

- `obsidian-gate.png`: original concept artwork generated for this installer with OpenAI imagegen on 2026-12-08. No game screenshots or extracted artwork were used.
- `compose.py`: deterministic original composition **Blade & Mana** and synthesized one-shot instruments, four-channel PAL ProTracker.
- `blade-and-mana.mod`: output from `python3 compose.py`.
- `music.ogg`: the same score rendered with openmpt123 (48 kHz stereo, no dither) and FFmpeg libvorbis quality 5.

These are installer assets, not assets extracted from Dark Messiah. The existing game package artwork is separate.

- `icon-master.png` and `pic1-master.png`: original imagegen artwork made for this installer on 2026-12-08; no extracted game art. Packaging converts these to RGB 512×512 and 1920×1080 respectively.

- `siege-cathedral.png` and `siege-enemies.png`: original minigame artwork generated with the built-in image tool. Exact prompts: [siege-prompts.md](siege-prompts.md). Enemy alpha is preserved.
