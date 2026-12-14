// [r]evo engine – arranging parts on the bed, using the free space inside other parts.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#pragma once

namespace revo {
namespace arrange {

// revo-engine --arrange <request> <result>. Request, numbers in mm:
//   revo-arrange-request 1
//   bed <x y>...            printable area
//   spacing <mm>            between parts
//   rotate <0|1>            try turns about Z
//   item <id>               then its silhouette: rings of points, outer and holes
//   ring <x y>...
//   end
// Result: one line per item, "<id> <tx> <ty> <angle>" (new point = R(angle) * point + t, angle in radians) or
// "<id> -" for an item that does not fit.
int cli(const char *in_path, const char *out_path);

} // namespace arrange
} // namespace revo
