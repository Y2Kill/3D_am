# Archive-host fixtures (ADR-0040)

Synthetic input archives only; no files from the owner's collection. `cases.json`
contains expected files, directories, sizes and SHA-256 from the generator's
input bytes. `SHA256SUMS` covers every corpus file except itself. The corpus is
below the task's 3 MiB ceiling.

Generate in a fresh project-shaped staging root under `.cache/`:

```text
python tools/fixtures/make_archives.py --root .cache/archive-fixture-generation
```

Windows creation tools default to installed WinRAR and 7-Zip; override `--rar`
and `--seven` if needed. Generation is manual, never part of CI. Existing
nonempty encoded case directories are not overwritten. Encoder metadata may
vary across tool versions; expected unpacked digests are independent of that
metadata. RAR4 is covered by the private H-6 registry because current WinRAR
cannot create it.

Cases cover RAR5 regular/store/solid/recovery, standard and Telegram-style volume
names, missing/reordered/truncated/zero/header-only volumes, store and compressed
payload corruption, data/header encryption, nested ZIP at the end and misleading
`.zip` extensions. 7z covers solid LZMA2, PPMd, BCJ2, split/arbitrary names,
start header crossing a volume boundary, trailing bytes in the last needed
volume, corruption, encryption, an empty archive and directory-only content.
Names include Cyrillic and Japanese. Error cases must fail at open or report an
explicit failed entry; none may return a successful extraction report.

Raw `split` is tested directly as a reserved unsupported protocol format. It
is not a handler fallback for 7z volumes.
