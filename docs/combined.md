# One composition from all measurements

`src/core/amounts.cpp`; tests and the study on calculated samples: `tests/test_amounts.cpp`.

**Unknowns.** The weight fractions w of the compounds that were found, are possible, or are expected: w ≥ 0, sum 1. Carbon counts as two:
graphite (XRD sees it) and amorphous carbon. The expected composition only says which compounds to consider; its numbers never enter.

**Observations.** Each method compares what it measured with what the composition w would give, on its own basis:

| Method | Equation | Uncertainty | Says nothing about |
|---|---|---|---|
| XRD, phases found | w_i = p_i · k, with p_i the share among the crystalline phases and k (their sum) unknown | LibreXRD's ±, 3 % of the value on top; × 1.5 when its amounts need care | k, and with it everything amorphous |
| XRD, "A or B" | w_A + w_B = p · k | the same | which of the two |
| XRD, not found | w_i = 0 ± (limit/2) · k | | amorphous forms of it |
| TGA, inert gas | loss 200–650 °C = Σ f_i w_i; f = 0.75 ± 0.15 for PVDF (the rest stays as char), 0.61 ± 0.08 for Na-CMC, 0.95 ± 0.1 for SBR and PTFE, 0.85 ± 0.1 for PAA (assumed, src/core/polymers.cpp), 0.8 ± 0.2 for other polymers | 0.3 % and 3 % of the loss | carbon, inorganic compounds |
| TGA, air | change from 150 °C to the end = Σ f_i w_i; polymers and amorphous carbon −1, LiFePO₄ +0.0507 | 0.3 % and 3 %, and that of f | which of the burnt parts; graphite: −0.8 ± 0.2 at 850 °C and above, −0.5 ± 0.3 below |
| TGA, air, the rise | the gain alone needs at least gain/0.0507 of LiFePO₄ (one-sided) | 0.3 % | |
| TGA, below 150 °C | loss = water | 0.3 % | |
| EDS, elemental analysis | moles of element e = at.%_e · k, k unknown | 5 % and 0.3 at.%; O, F 15 %. C is left out (carbon coating, contamination) | H, Li, Be; compounds of the same elements |
| XPS | not used for the bulk: 5–10 nm are not the sample | | the bulk |
| IR, Raman | identity only: which compounds are considered | | amounts |

A compound (no polymer, no carbon) that only XPS shows is taken as a surface layer: 0 ± 2 wt% of the sample. This is an assumption.

**Solution.** Weighted least squares with w ≥ 0; the weights follow the solution (relative errors). For each amount t (wt%, mol%, at.%, or the
sum of two or three compounds) χ²(t) is the best fit with that amount fixed. ± is where χ² rises by 1, the range where it rises by 4. This stays right
at zero and shows a singular direction for what it is: χ² does not rise.

A method that gives only ratios (XRD, EDS) must have seen at least 5 % of the sample; otherwise "nothing of it is there" would fit any ratio.

**Undecided**: χ² stays flat over more than 40 % of the 1 σ range (0.2 of it for a normal error), or 1 σ is more than 12 wt%. The program then gives the range and
looks for the smallest sum of two or three undecided compounds that is decided. Which measurement would help is calculated, too: it is added with the values of the best
fit, and helps when the amount is decided then.

**The sum of 100 %.** All is solved a second time with an unknown part that no method sees. An amount that is decided only without this part rests on
the assumption that nothing else is there, and is marked `*`. When the measurements fit much better with that part (χ² lower by more than 9), it is reported as
"seen by no method" and kept in the calculation.

**Contradictions.** Two methods contradict each other when their common fit is worse than their separate fits by more than 9 in χ² (3 σ). Nothing is averaged then: the
amount is given as the range of what each of them says without the other, and the text names the two, the compound, and the likely reason.

**Comparison with the expected composition** comes last: as expected (within 2 σ, at least 1 wt%), more, less, or not decided.

## Amounts on condition
An open amount is solved again without one, then two, of the unknowns that no measurement shows (carbon black first). It is given as "74 ± 8 if no carbon black" when it
is then decided, the fit is as good (χ² at most 4 higher) and the range at least 30 % narrower. The full range and the measurement that settles it are in the evidence.

## Where the assumed values come from (searched 2026-12-26)
"Extract": only the search engine's extract of the source was read, because the page refused access. Check these before citing them.

| Value | Source | Used |
|---|---|---|
| PVDF, inert gas | about 70 % lost at 450–600 °C (a US patent on PVDF graft polymers; extract, conditions not seen); 95 % + 2 % up to 800 °C (Netzsch application note AN 338; extract). The sources disagree | 0.75 ± 0.15 (was 0.65 ± 0.10) |
| Na-CMC | 38.6 % residue at 600 °C in Ar, 58 % of it Na₂CO₃ (cora.ucc.ie, thesis or paper; extract, no DOI seen) | not in the calculation: see below |
| SBR, PTFE | decomposition of SBR starts near 313 °C in N₂ (extract); nothing found for PTFE | assumed, 0.8 ± 0.2 for polymers with a formula |
| Graphite, air, 10 K/min | onset about 781 °C, doi:10.3390/nano14211754 (page read); another graphite kept 75 % at 1000 °C (extract) | −0.8 ± 0.2 from 850 °C (was −1 ± 0.02) |
| Amorphous carbon, air | mostly burnt above 450 °C, Ni and Wang, RSC Adv. 5 (2015) 30537, doi:10.1039/c5ra04744g (extract) | −1 ± 0.02 |
| LiFePO₄, air | 5.1 % for full oxidation (the same paper, extract); 5.03 % measured, finished near 530 °C (US 7632317, extract) | 0.0507 ± 0.003, runs to 600 °C or more |
| Carbon reducing LiFePO₄ | Fe₂P from 700–850 °C, by particle size, doi:10.1038/s41467-018-03324-7 (extract) | losses above 650 °C are not used in N₂ |
| Li₂CO₃ | decomposes from about 727 °C in Ar, doi:10.1007/s11663-022-02712-1 (extract) | not in the model |
| Water below 150 °C | none | assumed |

CMC, SBR and PTFE have no formula in the program: they are left out of the calculation, so their mass loss goes to the other compounds.

## Study (1500 calculated samples, seed 2)
Criterion fixed before the results: a share fails when a true share of 90 % within 2 σ (60 % within 1 σ; 85 % within 2 σ for the harder study) would give so few with a
probability below 1 %. The harder study adds: one XRD phase off by up to 30 % in a third of the samples, overlapping TGA steps, carbon reducing LiFePO₄, PVDF losing
45–100 %, O and F off by 10 % in EDS.

| | within 1 σ | within 2 σ | harder: 1 σ | harder: 2 σ |
|---|---|---|---|---|
| decided | 79 % | 97 % | 75 % | 95 % |
| decided, `*` | 80 % | 99 % | 72 % | 94 % |
| on condition, and it holds | 76 % | 98 % | 69 % | 93 % |
| narrow without a unique solution | 77 % | 97 % | 62 % | 96 % |

When the condition does not hold, half of these amounts are off by more than 2 σ, 5–6 wt% too high on average. The last line was 79 % (within 2 σ) before a fault was
found: "not found" limits were too tight when the crystalline share was open. A hidden glass is noticed in 0 of 241 samples.

## A hidden amorphous part
Not detectable from these numbers: a hidden glass keeps all ratios. LibreXRD's core lists broad features (`Pattern::broad`), but carbon black, binder and the sample holder give
them, too; not used yet. Help says how to measure it: an internal standard.
