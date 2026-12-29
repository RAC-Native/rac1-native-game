#pragma once

#include <game/enhance/movie_subtitles.h>
#include <game/render/mrp_2d.h>
#include <rac/ui/mp.h>

namespace rac1::mp {
namespace ui = rac::ui::mp;

class HdPainter final : public ui::Painter {
public:
    using Box = ui::Box;
    using Ink = ui::Ink;
    struct Target {
        Box box;
        int action;
    };
    std::vector<Target> targets;
    MrpChainFrame frame;
    float opacity = 1;
    bool prepare();
    void panel(Box b) override;
    void title(Box b, std::string_view s) override;
    float measure(std::string_view s) const override;
    void text(Box b, std::string_view s, Ink ink = Ink::kText) override;
    void highlight(Box b) override;
    void icon(Box b, int id, Ink ink) override;
    void legend(Box b, int key, std::string_view s) override;
    void sound(ui::Cue cue) override;
    void rect(Box b, uint32_t colour);
    void label(Box b, std::string_view s, Ink ink, float scale, bool centre = true);
    void hit(Box b, int action) { targets.push_back({b, action}); }

private:
    HostFont font;
    std::shared_ptr<gs::TexImage> atlas;
    void sprite(Box b, uint32_t colour, const uint8_t *glyph = nullptr, int texels = 16);  // (texels: the glyph's width on the sheet)
    float advance(uint8_t c) const;
};
} // namespace rac1::mp
