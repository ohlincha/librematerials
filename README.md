# LibreMaterials

**One sample, all its measurements in one table.** Drop in files from XRD, XPS, EDS, Raman, IR, TGA and battery cycling: each is
analysed by the code of its own Libre program and gives one row with what it found. Analysis only; it controls no
instrument.

**Latest release: [0.2.0](https://github.com/ohlincha/librematerials/releases/latest)** (2026-12-27): one composition from all measurements, amounts with conditions, own reference structures per sample.

![The example sample](docs/screenshot.png)

- **Table**: method, file, date, who, result, notes. A click shows the reasons and how far the result can be trusted.
- **Flow chart**: only when something is made from a sample (dried, mixed, cast, cycled). Boxes are samples, arrows what was done;
  a sample can come from several others.
- **Compounds / Compare**: what the measurements say together, and the samples side by side.
- **One file to send** (.lmsample): the table with all data files, opened on another computer.
- **References**: LibreXRD's built-in structures, your own CIFs, and a search of the Crystallography Open Database.

| Method | Reads | Result |
|---|---|---|
| XRD | .brml, .raw, .xrdml, .xy … (LibreXRD) | phases found, possible, not found |
| XPS | fit exports, .xlsx or text (LibreXPS) | compounds that fit; warns of laddering from charging |
| EDS | AZtec .oip, EMSA text (LibreEDS) | element percentages |
| Raman, IR | text and vendor exports (LibreRaman, LibreIR) | bands of known compounds (Raman: in every spectrum of a series or map) |
| TGA | text exports (LibreThermal) | mass-loss steps |
| Cycling | Neware .nda, .ndax (LibreCycler) | capacity, coulombic efficiency |

Other files (NMR, SEM pictures, Origin) are kept with the sample but not analysed.

## Build

LibreMaterials compiles the analysis cores of its sibling programs from their own source trees, so check them
out next to it, at the versions in [cmake/sisters.txt](cmake/sisters.txt) (`packaging/sisters.sh` does it; another version gives a warning):

```
librexrd/  librexps/  libreir/  libreraman/  librethermal/  libreechem/  libreeds/  librematerials/
```

```
cmake -S . -B build -G Ninja
ninja -C build
ctest --test-dir build
```

Other locations: `-DLIBREXRD_DIR=... -DLIBREXPS_DIR=... -DLIBREIR_DIR=... -DLIBRERAMAN_DIR=... -DLIBRETHERMAL_DIR=... -DLIBREECHEM_DIR=... -DLIBREEDS_DIR=...`. Needs Qt 6.2+ (Core, Widgets, Network), Eigen 3.4+ (for LibreRaman's code) and a C++17 compiler.

## License

MIT. C. André Ohlin, Umeå University.
