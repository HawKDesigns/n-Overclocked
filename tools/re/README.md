# Static-analysis helpers

Used to build `project/src/d3d/hook_map.h`. Python 3, no extra packages.

1. Decrypt and decompress `default.xex` into a flat image. `xexdump.cpp` does this with
   ReXGlue's own loader: compile it against the SDK's `src/filesystem` sources (or the
   `rexfilesystem-objects` object files from an SDK build) and run
   `xexdump default.xex default.pe`.
2. `python xref.py default.pe` indexes every `lis/addi`-style address reference and every
   `bl` call in `.text`, keyed by the functions in `.pdata`. It writes `default.xref.pkl`.
3. Query from Python:

```python
import os, sys; os.environ["NPLUS_IMAGE"] = "default.pe"; sys.path.insert(0, "tools/re")
from q import *
for a in str_addr("EffectsManager::LoadEffect"): print([hex(f) for f in refs_to(a)])
print(strings_in(0x822D7BF8)); print([hex(c) for c in callers(0x822D7BF8)])
```

`tools/stfs/stfs_extract.py <package> <outdir>` unpacks an STFS (LIVE/PIRS/CON) package
without the SDK.

These tools read your own copy of the game. Keep their output (decrypted images, indexes)
out of version control.
