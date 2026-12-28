/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 SPLNTR (splntrAVdesigns) */
/* The core's parameter table as JSON (stdout): [{"id","min","max","def","step"}, ...] in SPLFM_PARAMS order, the
 * order of splfm patch v2. For the Lab (src/lib/lab/splfm/core-params.json: its share links and the FM-1 link encode
 * a patch with it) and tests/gen_sysex_test.py. Built and run by tools/build_wasm.sh, which writes it beside the WASM:
 *   cc -Iapp/core -Ibase/include tools/params_json.c app/core/splfm_core.c app/core/splfm_presets.c -lm -o params_json */
#include <stdio.h>
#include "splfm_core.h"
int main(void)
{
    uint32_t i;
    printf("[\n");
    for (i = 0; i < SPLFM_NPARAM; i++) {
        const splfm_param_t *p = &SPLFM_PARAMS[i];
        printf("  {\"id\": \"%s\", \"min\": %.9g, \"max\": %.9g, \"def\": %.9g, \"step\": %.9g}%s\n", p->id, (double)p->min,
               (double)p->max, (double)p->def, (double)p->step, i + 1u < SPLFM_NPARAM ? "," : "");
    }
    printf("]\n");
    return 0;
}
