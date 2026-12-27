#pragma once
// The example sample (the offline simulator): an LFP electrode made in the laboratory with stated amounts, as made and
// after 100 cycles. All values are invented. Its XRD and TGA runs are real analyses by linked cores of calculated or
// simulated data (passed in, so the core library stays free of the program cores; one that is not given is left
// out); the other measurements are made up for the example and say so.
#include "core/samplemodel.h"

namespace lm {

Material exampleMaterial(const Measurement &madeXrd, const Measurement &cycledXrd, const Measurement &madeTga = {},
                         const Measurement &madeAir = {}, const Measurement &cycledTga = {});

}  // namespace lm
