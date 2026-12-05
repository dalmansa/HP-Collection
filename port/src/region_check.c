/* Region BSS self-check, after the first gameplay chapter finishes loading.
 * patch_gen.py calls this at CGameChapter::Start's epilogue: its stack buffer
 * still holds data/packages/plfs/<chapter>.pkg. Frontend chapters are skipped.
 * Reads only, on the guest thread; no polling thread or gameplay state changes.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "recomp/gen/recomp_types.h"

#ifndef REGION_PROFILE
#define REGION_PROFILE "poa-usa"
#endif

void hppoa_RegionCheck(uint32_t chapter_path)
{
    (void)chapter_path;  /* GoF bring-up: PoA's clock and device check, not for this title */
}
