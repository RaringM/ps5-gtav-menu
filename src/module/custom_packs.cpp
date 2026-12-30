// The custom-pack lane as its own translation unit: pack selection and loading, the pack rows, the
// texture card and the retail template export (features/custom_*.inc). It shares the build
// configuration, the native table and the result helpers with features.cpp through
// features_internal.hpp, which also declares the functions each side calls in the other.
#include "features_internal.hpp"

namespace gtavmenu {
namespace features {

#if GTAV_MENU_CUSTOM_PACK_ENGINE && defined(GTAV_MENU_CUSTOM_LANE_HEADER)
#include GTAV_MENU_CUSTOM_LANE_HEADER
#endif
// The fragments use one another's definitions in this order; keep clang-format from sorting them.
// clang-format off
#include "features/custom_engine.inc"
#include "features/custom_rpf.inc"
#include "features/custom_pack_card.inc"
#include "features/custom_retail_export.inc"
// clang-format on

}  // namespace features
}  // namespace gtavmenu
