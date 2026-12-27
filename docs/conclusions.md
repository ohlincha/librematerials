# From the measurements to one answer

What LibreMaterials answers for one compound in one sample. The rule is `src/core/evidence.cpp`; `tests/test_materials.cpp` reads
the tables below and checks every cell, with LiF as the compound.

Each measurement says *found*, *possible* (some of its signals fit), *hidden* (its signals would lie under those of another compound)
or *not seen* (looked for within what the method sees). How much that counts is the verdict of its own program: *good* (Usable), *care* (Usable, with
care; phases not identified), *unchecked* (no checker for this method), *unusable* (Not reportable, no weight).

| Answer | When |
|---|---|
| Present | found by one good measurement, or with care by two different methods, or clear on its own (below) |
| Could be present | there is a sign of the compound (found, possible, hidden), but nothing settles it |
| Not found | no sign of it. With `*`: not certain, and the reason says why |
| Not determined | not seen by a deeper method, while XPS shows its elements and cannot tell the compound |
| Measurements disagree | one method both found it and did not |
| No data | nothing that looked for it has weight |

## XRD and XPS

*unusable, F*: the species of the XPS cannot be used, but it shows F (Li 1s may be another element's).
*silent, F*: its species count, but say nothing about this compound.

| XRD \ XPS | none | found, good | found, care | possible, good | possible, care | not seen, good | not seen, care | unusable | unusable, F | silent, care, F | silent, good, F |
|---|---|---|---|---|---|---|---|---|---|---|---|
| none | No data | Present | Could be present | Could be present | Could be present | Not found | Not found* | No data | No data | No data | No data |
| found, good | Present | Present | Present | Present | Present | Present | Present | Present | Present | Present | Present |
| found, care | Could be present | Present | Present | Could be present | Could be present | Could be present | Could be present | Could be present | Could be present | Could be present | Could be present |
| possible, good | Could be present | Present | Could be present | Could be present | Could be present | Not found | Could be present | Could be present | Could be present | Could be present | Could be present |
| possible, care | Could be present | Present | Could be present | Could be present | Could be present | Not found | Could be present | Could be present | Could be present | Could be present | Could be present |
| hidden, good | Could be present | Present | Could be present | Could be present | Could be present | Not found | Could be present | Could be present | Could be present | Could be present | Could be present |
| hidden, care | Could be present | Present | Could be present | Could be present | Could be present | Not found | Could be present | Could be present | Could be present | Could be present | Could be present |
| not seen, good | Not found | Present | Could be present | Could be present | Could be present | Not found | Not found | Not found | Not determined | Not determined | Not found |
| not seen, care | Not found* | Present | Could be present | Could be present | Could be present | Not found | Not found | Not found* | Not determined | Not determined | Not found* |
| unusable | No data | Present | Could be present | Could be present | Could be present | Not found | Not found* | No data | No data | No data | No data |

XRD does not see thin or amorphous layers: alone it does not overrule a signal in XPS, and it does not settle a compound whose elements XPS shows.

## Other combinations

| Measurements | Answer |
|---|---|
| Raman found, unchecked | Could be present |
| Raman possible, unchecked | Could be present |
| Raman not seen, unchecked | Not found* |
| TGA possible, unchecked | Could be present |
| TGA possible, unchecked + XRD not seen, good | Not found |
| TGA possible, unchecked + XRD not seen, care | Could be present |
| XRD not seen, care + XPS silent, care, F + Raman found, unchecked | Could be present |
| EDS not seen, good | No data |
| EDS not seen, good + XRD not seen, care | Not found* |
| EDS not seen, good + XRD found, good | Present |
| XRD found, good + XRD not seen, good | Measurements disagree |
| XRD found, good + XRD not seen, care | Present |
| XRD found, care + XRD not seen, good | Could be present |
| XRD found, care + XRD found, care | Could be present |
| XRD possible, care + XRD not seen, good | Not found |
| XRD not seen, care + XRD not seen, care | Not found* |
| XRD not seen, care + Raman not seen, care | Not found |
| XRD not seen, care + Raman not seen, unchecked | Not found* |
| XRD not seen, good + Raman found, unchecked | Could be present |
| XRD not seen, good + IR not seen, good + XPS unusable, F | Not determined |
| XRD not seen, good + XPS not seen, good + XPS unusable, F | Not found |
| XRD not seen, good + XPS not seen, care + XPS unusable, F | Not found |
| XRD not seen, good + Raman not seen, unchecked + XPS possible, good | Could be present |
| XRD possible, care + XPS unusable, F | Could be present |
| XRD found, care + Raman found, care + XPS not seen, good | Present |

EDS does not detect Li, so it says nothing about LiF.

*F* stands for any element of the compound that XPS shows, except

- H, C and O, which are on every surface;
- elements that a compound found in the same sample accounts for (next to LiFePO₄, the P says nothing about Li₃PO₄);
- a signal that may be another element's (Li 1s under Fe 3p).

An element of the compound that was measured and is not there makes it *Not found*; one that was not measured does not.

## A clear phase in XRD

A phase is clear when at least 8 of its lines lie on 8 peaks, no strong line is missing, and its refined cell is within 1 % of the reference
on every axis.

**Other peaks not explained.** They say that something else is there, too. The scan needs care, so what was not found is not certain, but a
clear phase is *Present*. Not when less than half of the pattern is explained ("Phases identified in part").

**A wavelength the file does not give.** LibreXRD then assumes Cu Kα and asks for care. A clear orthorhombic, monoclinic or triclinic
phase supports the assumption, and the scan counts as if the file gave it. The scan alone cannot prove it: a compound of the same structure
with all three axes 16 % longer, measured with Co Kα, would look the same (related structures usually differ in their proportions, too). The details of the scan always say that Cu Kα was assumed. With another tube the whole cell would come out wrong (Co 14 % too small, Mo 2.2 times
too large). A cubic phase supports nothing: Al with Cu Kα and a cell 16 % larger with Co Kα give the same pattern. Hexagonal,
trigonal and tetragonal phases have such near doubles too. A scan with other faults, or a file that names another tube, still needs care.

## Amounts and elements

`src/core/combine.cpp`, tested by `testCombine`. The answers above stay as they are; this says what they mean for the expected composition
(File ▸ Expected composition, weight %). Without one, only the first compound of the chemistry counts as expected.

| Answer | Amounts | All methods together |
|---|---|---|
| Present | any | Confirmed, by the methods that found it |
| Measurements disagree | any | Contradicted |
| Not found, certain | expected more than twice the limit of a good XRD scan, crystalline compound | Contradicted by XRD (amorphous?) |
| Not found | expected, near or below the limit, or not certain | Not seen, although expected, with the limit |
| Not found | not expected | Not found |
| Could be present, Not determined, No data | any | Unknown, with the methods that could tell |

Elements, at.% without H: the expected composition, XRD (bulk, crystalline part) and XPS (surface) stay beside each other; nothing is averaged.
A difference gets one sentence, as a question, when it is larger than 2 σ and 2 at.%. σ of XPS is taken as 10 % of the value (20 % when its
amounts need care), σ of XRD is LibreXRD's own.
