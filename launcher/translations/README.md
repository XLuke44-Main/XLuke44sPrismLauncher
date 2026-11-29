# Qt Translation Conversion Instructions

### Decompile (`.qm` → `.ts`)

bash

```bash
lconvert -i mmc_<lang_code>.qm -o mmc_<lang_code>.ts
```

### Compile (`.ts` → `.qm`)

bash

```bash
lrelease mmc_<lang_code>.ts -qm mmc_<lang_code>.qm
