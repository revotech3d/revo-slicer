#pragma once

#include "GLModel.hpp"
#include "GLTexture.hpp"

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/Point.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace Slic3r {
namespace GUI {

// [r]evo flat belt: draws the belt around the current plate the way the selected Belt mode uses
// it, in the 3D view and in the print preview. Sequential and Plates show the copies still to
// come as grey ghosts along the belt, fading towards the front; Long parts shows a longer belt,
// Endless the infinity sign behind it; Fixed bed shows the eject arrow when Eject is on. The mode
// is named along the left side of the plate. Nothing is drawn for other printers.
class FlatBeltPreview
{
public:
    // Belt: the belt strip, drawn before the plates so the plate name and number stay on top.
    // Overlay: ghosts, signs and the mode name, drawn after the plates.
    enum class Pass { Belt, Overlay };
    void render(const Transform3d &view_matrix, const Transform3d &projection_matrix, bool bottom, Pass pass);

private:
    struct Ghost
    {
        BoundingBoxf3 box;
        float         alpha;
    };

    void render_label(const Transform3d &view_matrix, const Transform3d &projection_matrix,
                      const std::string &text, const BoundingBoxf &bed);
    // Long parts: "Segment 1 of 2" along the right edge of each segment's bed.
    void render_plate_labels(const Transform3d &view_matrix, const Transform3d &projection_matrix);

    struct PlateLabel
    {
        GLTexture texture;
        GLModel   quad;
    };

    GLModel     m_box_faces; // unit cube, scaled and moved per ghost
    GLModel     m_box_edges;
    GLModel     m_quad;      // unit square, the belt strip pieces
    GLModel     m_infinity;
    GLModel     m_arrow;
    GLModel     m_label_quad;
    GLTexture   m_label_texture;
    std::string m_label_text;
    BoundingBoxf m_label_bed;
    // Long parts: segment boundaries on the first layer, {x0, y, x1}, and the settings they were planned for.
    std::vector<std::array<double, 3>> m_segment_lines;
    std::vector<std::array<double, 4>> m_segment_plates; // Long parts: the bed under each segment, x0 y0 x1 y1 in the part's frame
    std::string                        m_segment_key;
    std::vector<std::unique_ptr<PlateLabel>> m_plate_labels; // one per m_segment_plates entry, rebuilt with them
};

} // namespace GUI
} // namespace Slic3r
