// Include from test_widescreen.cpp, after Screen(). Reconstruct the one
// button whose label changes at runtime, using the same two pictures and
// font face as the game. The rest comes from the recorded menu.
struct MenuPreview {
    std::unique_ptr<Widget> screen;
    letters::Letters plain;
    alignas(8) uint8_t menu[0x140] = {}, button[0x160] = {};

    MenuPreview(std::unique_ptr<Widget> captured, const letters::Letters& title) : screen(std::move(captured)), plain(title) {
        // The local font capture has the three layers of FONT_OVERLOAD24GRAD1.
        // Its unadorned middle layer is the face used by FONT_OVERLOAD24.
        plain.layers = {title.layers.at(1)};
        At<uint32_t>(menu, 0) = wide::kMainMenu;
        At<int>(menu, 0x38) = 800;
        At<int>(menu, 0x3C) = 600;
        At<void*>(menu, 0x9C) = button;
        At<void*>(button, 0x14) = menu;
        At<void*>(button, 0x120) = *reinterpret_cast<void**>(pvp::game::kDuelPicture);
        for (const auto& child : screen->in) {
            if (child->lines.empty()) continue;
            if (child->lines.front().find("I 650154 ") == 0)
                At<pvp::game::GRect>(button, 0x30) = At<pvp::game::GRect>(child.get(), 0x30);
            // The capture shows all four buttons lit. With the mouse over
            // none of them, the glass and other labels are on the panel.
            if (At<int>(child.get(), 0x30) >= 560) child->lines.clear();
        }
        CHECK(At<int>(button, 0x38) == 199 && At<int>(button, 0x3C) == 115);
        At<pvp::game::GRect>(button, 0xC0) = {0, 0, 1, 0};
        At<pvp::game::GRect>(button, 0xD0) = At<pvp::game::GRect>(button, 0xE0) = {0, 115, 199, 115};
    }

    static void __fastcall Glass(void* b, void*, void* to) {
        if (At<uint8_t>(b, 0x59)) scene::Part(to, At<void*>(b, 0x120), 0, 0, &At<int>(b, 0xD0));
    }

    bool Paint(void* to, bool over, bool forceLabel = false) {
        Call(wide::kDrawWidget, screen.get(), nullptr, to);
        // Copy the pen as the widget manager does, then set its origin to
        // the button. Move left/right via the normal widescreen widget path.
        alignas(8) uint8_t pen[0x80];
        memcpy(pen, to, sizeof pen);
        Call(0x4CD190, pen, At<int>(button, 0x30), At<int>(button, 0x34));
        At<uint8_t>(button, 0x59) = over;
        At<double>(button, 0x108) = over ? 1.0 : 0.0;
        wide::Set<float> move(wide::g.widget, wide::MoveOf(button, wide::kMainMenu));
        wide::Set<void*> face(*reinterpret_cast<void**>(pvp::game::kDuelFont), &plain);
        wide::Set<decltype(pvp::game::oDrawButton)> glass(pvp::game::oDrawButton, &Glass);
        wide::Set<bool> renamed(pvp::game::g_duelRenamed, false);
        // For the timing control, force just the button to redraw. The
        // preceding menu pass still sees the actual overlay state.
        wide::Set<decltype(wide::g_menuCovered)> coverage(wide::g_menuCovered, forceLabel ? nullptr : wide::g_menuCovered);
        const bool covered = wide::g_menuCovered && wide::g_menuCovered();
        pvp::game::hDrawButton(button, nullptr, pen);
        CHECK(pvp::game::g_duelRenamed != covered);
        return pvp::game::g_duelRenamed;
    }
};
