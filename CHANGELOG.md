## 0.2.6 (2 January 2027)

- Settings ▸ Appearance: "Same as the desktop" (was "Follow the desktop"); the saved setting is unchanged.
- EDS: an EMSA export saved as UTF-16 (little or big endian, with a byte-order mark or without) is read like a plain-text one
  (0.2.5 refused it), also with blank lines first; one cut short by a byte is refused as damaged. Needs LibreEDS with this change (cmake/sisters.txt).
- A .dta file is taken for a Gamry file only when its first lines are a Gamry header (EXPLAIN, or the experiment's name, then a TAG line; any case), whatever its
  name or folder; another program's .dta is listed and shown as "Not read: not a Gamry data file" (before, every .dta was
  filed as electrochemistry by its extension alone).
- A saved copy of the example sample opens like the original: amounts shown, no "file missing", still marked simulated (in the
  title, the status line, `state`, and the exported results). A copy sent of it packs no files (its names are made up) and stays
  the example.
- A project written by a newer version opens with a note that some entries are not shown, naming them (`state`: `not_shown`;
  also in the exported results). Those entries, and values this version does not know (a new method), are kept and written
  back unchanged when it is saved, also into a sent copy and after analysing again, at every level (an amount line
  without a value, a part without stages); the format version stays the newer one.

# 0.2.5 (2 January 2027)

- A project whose data files were moved or deleted says so when it opens: those rows are marked "file missing", their
  earlier results are kept but count in nothing (amounts, evidence, the number of samples) and every export names them (before, the old numbers were used, and exported, without
  a word until the project was analysed again).
- Import from a folder: an EDS (EMSA) text export saved as UTF-16, and an XPS text export with a byte-order mark, are
  recognised by their content as before (an EMSA export in UTF-16 beside an XRD scan of the same name was attached to the
  scan as a side file). Project files named in capitals (.LMPROJ, .LMSAMPLE) are no longer listed as measurements. An EMSA export saved as UTF-16 is refused with the reason (save it as plain text).
- A sent sample (.lmsample) can name only reference structures that came with it, as already for the data files.

# 0.2.4 (1 January 2027)

- TGA: a LibreThermal run file that gives masses in % of the dry mass (at 120 °C) is counted on the basis of the specimen as
  weighed, for water, loss, net change, gain, residue and the evidence from them (10 mg, 2 % water, 10 % loss: 2.04 / 10.20 /
  −8.16 became 2.00 / 10.00 / −10.00). The step list still shows LibreThermal's own numbers.
- EDS, several spectra: the uncertainty of the mean is s/√n of each spectrum's own at.% (GUM, JCGM 100:2008, 4.2.3); it was half
  the range over √n of the wt%, which also ignored that the normalisation varies.
- Calculations checked against published formulas and worked examples (new tests).

# 0.2.3 (1 January 2027)

- Driven from outside, as the other programs now: an absolute `LIBREMATERIALS_REMOTE` is checked with links and `..` resolved;
  files are written through the program's own new file beside the target (never through a link, fsync), a replaced file keeps
  its mode; the 10 s for a whole command are kept per connection, precisely; while closing or inside a command only `state`
  and `help` are answered, and `closing` stays set until the program has ended.

# 0.2.2 (30 December 2026)

- Driven from outside: the window listens from the start, and `librematerials-cli --remote COMMAND` does everything the window does
  (open, new sample, import a folder, add files, the table and its menu, made from, edit, composition, views, results, export, send,
  references, COD search, appearance, picture, quit). Answers are JSON; see AGENTS.md. Only the window opened first listens.
  On Linux and macOS the commands go through a folder only this user can open. Unsaved changes are never lost by a command:
  it asks for `save` or `--discard`, and a new file is never written over an existing one without `--replace`.

# 0.2.1 (28 December 2026)

Repairs after a review of 0.2.0:

- Two samples from one file in the same stage give no composition, and the program says why. A file with several samples asks which one belongs to this sample.
- Every measurement that gives amounts is used, in whatever order the files were added (before, some were left out without a word).
- A phase that was measured but whose mass the program cannot count gives no composition, instead of the rest being scaled up to 100 %.
- When no mixture of the compounds can explain a measurement, there is no composition, only the reason.
- Analyse again keeps the chosen sample and says which results could not be renewed.
- An XPS species written as "label (compound)" stands for the compound in the brackets.
- An XRD limit ("< x") bounds only the crystalline part of a compound that may also be amorphous (carbon), never its whole amount.
- Listing a compound as expected no longer changes how XPS (surface) and bulk are compared.
- EDS spectra quantified with different elements give no amounts, and say why; an element not reported is not taken as zero.
- Where methods contradict each other, mol % widens too and no single value is given.
- Import: a text export of another technique beside a scan (an EDS export next to an XRD file) is a measurement of its own, not a side file.
- Raman: every spectrum of a series or map is used; each finding says in how many spectra it shows. Of a map with more than 500 spectra the first 500 are used, and this is said.
- Project files: a missing number stays missing (an element without a value is left out, not read as 0 at.%; missing water loss stays unknown). "Air" is air whatever its case; a gas other than air or inert gas gives no amounts.
- A DSC run on its own is rejected with a plain reason: DSC adds no amounts yet; a TGA run does.
- A TGA mass gain in air outside 300–600 °C, or at a temperature not known (projects saved before this version), keeps the whole mass change of that run out of the amounts, since the gain stays in it.
- A result whose file is missing, unreadable or no longer holds the sample (Analyse again) enters no composition; the notes and both exports say which.
- EDS element amounts marked as not reportable are not used, and the notes say so.
- Two exports of the same acquisition (same name with another extension, or the same numbers) count once, not twice with half the uncertainty.
- Two crystal forms of one compound are one amount, their sum, not two measurements of the same amount; in the XRD column a form without an uncertainty counts with 20 % of itself; mol % only when both forms give it.
- No composition, with the reason, when an EDS element (1 at.% or more) is in none of the compounds, when XRD finds crystals of a compound taken as amorphous (a polymer), or when an expected compound has no usable formula.
- Project files: a TGA run whose gas is not stated keeps its mass changes; at.% and phase shares below 0 or above 100 are read as missing.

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
