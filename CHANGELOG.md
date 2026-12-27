# 0.2.0

- One composition from all methods together, with the amounts that depend on a condition ("79 ± 5 if no carbon black").
- Formulas with brackets count in the amounts; a name in a composition that the program does not know is said, not left out.
- Polymers as compounds you can enter (PVDF, CMC, SBR, PTFE, PAA, with assumed TGA losses), also as "A + B" or "A or B".
- Your own crystal structures (CIF) for each sample (Settings ▸ XRD references ▸ For this sample).
- Import of a folder: each folder with measurements becomes a sample with the folder's own name; several rows can be moved at once.
- Compare: one row per sample when there are more than six.
- The gas of a TGA run can be set by hand (right-click).
- With the newest LibreXRD and LibreThermal and LibreXPS 0.2.1. The references of battery materials are part of this program.
- Compounds: weight % and mol% of the crystalline phases from XRD, with uncertainty; "< x" is the limit for a phase not found.
- Elements: at.% of XRD (bulk) beside XPS (surface) and the composition you expect (File ▸ Expected composition). Differences larger than the uncertainties are said in one sentence.
- Per compound what all methods say together: confirmed, contradicted, not seen although expected, unknown and which method could tell.
- Export of these results as JSON or text (File ▸ Export results, or `--export FILE` after the sample file).
- Graphite is found beside LiFePO₄ and its amount counts with the others; the example has flake graphite.
- A foil at its own height no longer makes a clear LiFePO₄ uncertain.
- Phases with nearly the same lines (Al or LiF) are shown as "or", as possible; rough amounts are marked "(1 line)".
- "Found by" and "Confirmed by" name checked methods only; Raman and IR are listed as not checked. An assumed uncertainty (XPS) is called assumed.
- The compounds table fits 1366 × 768 without cut words. Help describes amounts and elements.
