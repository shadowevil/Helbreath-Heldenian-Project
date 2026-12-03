#include "screen_create_account.h"
#include "fixed_text.h"
#include "front_end_backdrop.h"
#include "game.h"
#include "game_mode_manager.h"
#include "input.h"
#include "global_def.h"
#include "asio_socket.h"
#include "credential_rules.h"
#include "misc.h"
#include "localization.h"
#include "game_fonts.h"
#include "text_lib_ext.h"
#include "overlay_log_res_msg.h"
#include "text_field_renderer.h"
#include "packet/shared_packets.h"
#include "audio_manager.h"
#include "panel_kit.h"
#include "renderer.h"
#include "text_renderer.h"
#include "log.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

using namespace hb::shared::net;

// screens.json "create_new_account" (HH-0087, composed HH-0612): the main menu backdrop with a blank stone tablet. The
// original 800x600 screen maps onto the art's centre 4:3 region (x 240-1680, 1.8 art px per UI unit); the form
// is laid out in UI units on the tablet, whose top-left is UI (403,194), and drawn at the kit's own size
constexpr float art_width = 1920.0f;
constexpr float art_height = 1080.0f;
constexpr float classic_art_x = 240.0f;
constexpr float classic_art_scale = 1.8f;
constexpr float tablet_x = 403.0f;
constexpr float tablet_y = 194.0f;
constexpr int form_w = 340;
constexpr int form_h = 296;

// Form-relative layout (UI units)
constexpr int title_y = 24;
constexpr int label_x = 30;
constexpr int field_x = 102;
constexpr int field_y = 66;
constexpr int field_step = 30;
constexpr int field_w = 208;
constexpr int field_h = 18;
constexpr int field_pad_x = 5;   // the text starts inside the inset's bevel
constexpr int field_pad_y = 2;
constexpr int rule_y = 192;
constexpr int help_y = 208;
constexpr int help_step = 15;
constexpr int button_x = 42;
constexpr int button_step = 90;
constexpr int button_y = 250;
constexpr int button_w = hb::client::regular_button.x;
constexpr int button_h = hb::client::regular_button.y;

constexpr hb::shared::render::Color label_color{222, 206, 180};   // light parchment
constexpr hb::shared::render::Color title_fill{240, 228, 204};
constexpr hb::shared::render::Color title_glow{10, 6, 4};
constexpr hb::shared::render::Color help_color{255, 181, 0};
constexpr float field_darken = 0.55f;

// The glow's look at 1x (a 5 px square dilate, a 2.5 px blur, 85% opaque); baked at the window's resolution
constexpr int glow_dilate_px = 2;
constexpr float glow_blur_px = 2.5f;
constexpr float glow_alpha = 0.85f;

Screen_CreateAccount::Screen_CreateAccount(CGame* game)
    : IGameScreen(game)
{
}

void Screen_CreateAccount::on_initialize()
{
    m_game->m_arrow_pressed = 0;

    m_screen.load(*m_game->m_Renderer, "create_new_account");

    m_controls.set_screen_size(LOGICAL_WIDTH(), LOGICAL_HEIGHT());
    m_controls.set_hover_focus(false);
    m_controls.set_enter_advances_focus(true);
    m_controls.set_default_button(BTN_CREATE);

    m_controls.set_clipboard_provider(
        [] { return hb::shared::input::get_clipboard_text(); },
        [](const std::string& s) { hb::shared::input::set_clipboard_text(s); }
    );

    auto textbox_renderer = [](const cc::control& c) {
        auto& field = static_cast<const cc::text_input&>(c);
        hb::client::draw_text_field(field, GameClock::get_time_ms(),
            hb::shared::text::TextStyle::with_shadow(GameColors::InputValid),
            hb::shared::text::TextStyle::with_shadow(GameColors::InputInvalid));
    };

    auto* tb_account = m_controls.add<cc::textbox>(TXT_ACCOUNT, cc::rect{0, 0, 1, 1}, 11);
    tb_account->set_character_filter(hb::shared::credentials::name_chars);
    tb_account->set_validator([](const std::string& s) {
        return hb::shared::credentials::is_valid_new_name(s);
    });
    tb_account->set_render_handler(textbox_renderer);

    auto* tb_password = m_controls.add<cc::textbox>(TXT_PASSWORD, cc::rect{0, 0, 1, 1}, 11);
    tb_password->set_hidden(true);
    tb_password->set_validator([](const std::string& s) {
        return hb::shared::credentials::is_valid_new_password(s);
    });
    tb_password->set_render_handler(textbox_renderer);

    auto* tb_confirm = m_controls.add<cc::textbox>(TXT_CONFIRM, cc::rect{0, 0, 1, 1}, 11);
    tb_confirm->set_hidden(true);
    tb_confirm->set_validator([this](const std::string& s) {
        auto* pw = m_controls.find_as<cc::textbox>(TXT_PASSWORD);
        return !s.empty() && pw && s == pw->text();
    });
    tb_confirm->set_render_handler(textbox_renderer);

    auto* tb_email = m_controls.add<cc::textbox>(TXT_EMAIL, cc::rect{0, 0, 1, 1}, 49);
    tb_email->set_validator([](const std::string& s) {
        return CMisc::is_valid_email(s);
    });
    tb_email->set_render_handler(textbox_renderer);

    // Kit buttons at the control's bounds
    auto draw_button = [this](const cc::control& c, std::string_view label, bool lit) {
        const auto sb = c.screen_bounds();
        const hb::client::panel_kit& kit = m_game->get_panel_kit();
        kit.button(kit.style_of(hb::client::button_layout::small), label, {sb.x, sb.y, sb.w, sb.h}, lit);
    };

    auto* btn_create = m_controls.add<cc::button>(BTN_CREATE, cc::rect{0, 0, 1, 1});
    btn_create->set_on_click([this](int) { submit_create_account(); });
    btn_create->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_create->set_render_handler([this, draw_button](const cc::control& c) {
        // Only highlight when all fields are valid
        bool all_valid = true;
        for (int id = TXT_ACCOUNT; id <= TXT_EMAIL; id++)
        {
            auto* tb = m_controls.find_as<cc::textbox>(id);
            if (tb && !tb->is_valid()) { all_valid = false; break; }
        }
        draw_button(c, hb::client::tr("ui.button.create"), all_valid && c.is_highlighted());
    });

    auto* btn_clear = m_controls.add<cc::button>(BTN_CLEAR, cc::rect{0, 0, 1, 1});
    btn_clear->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_clear->set_on_click([this](int) {
        for (int id = TXT_ACCOUNT; id <= TXT_EMAIL; id++)
        {
            auto* tb = m_controls.find_as<cc::textbox>(id);
            if (tb) tb->text().clear();
        }
        m_controls.set_focus(TXT_ACCOUNT);
    });
    btn_clear->set_render_handler([draw_button](const cc::control& c) {
        draw_button(c, hb::client::tr("ui.button.clear"), c.is_highlighted());
    });

    auto* btn_cancel = m_controls.add<cc::button>(BTN_CANCEL, cc::rect{0, 0, 1, 1});
    btn_cancel->set_on_click([this](int) { hb::client::change_game_mode(m_game, GameMode::MainMenu); });
    btn_cancel->set_click_sound([this] { audio_manager::get().play_game_sound(sound_type::effect, 14, 5); });
    btn_cancel->set_render_handler([draw_button](const cc::control& c) {
        draw_button(c, hb::client::tr("ui.button.cancel"), c.is_highlighted());
    });

    m_controls.set_focus_order({TXT_ACCOUNT, TXT_PASSWORD, TXT_CONFIRM, TXT_EMAIL,
                                BTN_CREATE, BTN_CLEAR, BTN_CANCEL});
    m_controls.set_focus(TXT_ACCOUNT);
    update_layout();
}

void Screen_CreateAccount::bake_title_glow()
{
    // Baked from the kit's title_red recipe (face, size, tracking) at the window's resolution, so the glow sits
    // exactly behind the kit's title; redone when the UI scale changes
    m_title_glow.reset();
    const float scale = m_game->m_Renderer->ui_scale();
    m_glow_scale = scale;
    hb::shared::text::ITextRenderer* text = hb::shared::text::GetTextRenderer();
    if (!text)
        return;
    const hb::client::panel_kit& kit = m_game->get_panel_kit();
    hb::shared::text::text_run run = kit.recipe_run("title_red");
    if (run.face <= 0)
        return;
    run.pixel_size = text->drawn_size(run);
    run.tracking *= scale;
    const int dilate = (std::max)(1, static_cast<int>(std::lround(static_cast<float>(glow_dilate_px) * scale)));
    const float blur = glow_blur_px * scale;
    hb::shared::render::Color color = title_glow;
    color.a = static_cast<uint8_t>(glow_alpha * 255.0f);
    m_title_glow.reset(text->bake_glow(hb::client::tr("ui.main_menu.new_account"), run, color, dilate, blur));
    if (!m_title_glow)
    {
        hb::logger::error("Create account title glow not rendered");
        return;
    }

    // The pad around the title's ink, in UI units
    m_glow_pad = static_cast<float>(hb::shared::text::ITextRenderer::glow_pad(dilate, blur)) / scale;
    m_glow_w = static_cast<float>(m_title_glow->get_width()) / scale;
    m_glow_h = static_cast<float>(m_title_glow->get_height()) / scale;
}

void Screen_CreateAccount::draw_title(const hb::client::panel_kit& kit, int cx, int cy) const
{
    // "New Account" in the kit serif title with a soft dark glow behind it (user, 2026-11-25: variant D), the
    // wave flourishes either side as the kit's titles have
    const auto& title_text = hb::client::tr("ui.main_menu.new_account");
    if (m_title_glow)
    {
        const hb::shared::text::ink_box ink = kit.drawn_ink("title_red", title_text, cx, cy, hb::client::text_anchor::middle);
        // On a whole window pixel, so the baked texels land 1:1 at a fractional UI scale
        const float scale = m_game->m_Renderer->ui_scale();
        const float x = std::round((ink.left - m_glow_pad) * scale) / scale;
        const float y = std::round((ink.top - m_glow_pad) * scale) / scale;
        m_game->m_Renderer->draw_texture_region(m_title_glow.get(), 0.0f, 0.0f,
            static_cast<float>(m_title_glow->get_width()), static_cast<float>(m_title_glow->get_height()),
            x, y, m_glow_w, m_glow_h);
    }
    kit.text("title_red", title_text, cx, cy, hb::client::text_anchor::middle, title_fill);
    const int reach = kit.drawn_width("title_red", title_text) / 2 + 14 + kit.flourish_size("divider_wave", 0.336f).x / 2;
    const int fy = kit.cap_middle("title_red", title_text, cy, hb::client::text_anchor::middle);
    kit.flourish("divider_wave", cx - reach, fy, false, 0.336f);
    kit.flourish("divider_wave", cx + reach, fy, true, 0.336f);
}

void Screen_CreateAccount::on_uninitialize()
{
    m_screen.release();
    m_title_glow.reset();
    m_glow_scale = 0.0f;
}

void Screen_CreateAccount::update_layout()
{
    m_fit = hb::shared::render::height_fit(m_game->m_Renderer->get_screen_extent(), art_width, art_height);
    if (m_glow_debounce.update(m_glow_scale, m_game->m_Renderer->ui_scale()))
        bake_title_glow();

    // The form is centred on the tablet, which the fit places; it is drawn at the kit's own size
    const float centre_x = classic_art_x + (tablet_x + static_cast<float>(form_w) / 2.0f) * classic_art_scale;
    const float centre_y = (tablet_y + static_cast<float>(form_h) / 2.0f) * classic_art_scale;
    m_form_x = static_cast<int>(std::lround(m_fit.x(centre_x) - static_cast<float>(form_w) / 2.0f));
    m_form_y = static_cast<int>(std::lround(m_fit.y(centre_y) - static_cast<float>(form_h) / 2.0f));

    // The textbox controls cover the text inside each inset, so the caret and clicks line up with the text
    for (int i = 0; i < 4; i++)
    {
        if (cc::control* field = m_controls.find(TXT_ACCOUNT + i))
            field->set_local_bounds(cc::rect{m_form_x + field_x + field_pad_x, m_form_y + field_y + field_step * i + field_pad_y,
                field_w - 2 * field_pad_x, field_h - 2 * field_pad_y});
    }
    for (int i = 0; i < 3; i++)
    {
        if (cc::control* button = m_controls.find(BTN_CREATE + i))
            button->set_local_bounds(cc::rect{m_form_x + button_x + button_step * i, m_form_y + button_y, button_w, button_h});
    }
}

void Screen_CreateAccount::on_update()
{
    update_layout();
    update_controls(m_controls);

    if (m_controls.escape_pressed())
        hb::client::change_game_mode(m_game, GameMode::MainMenu);
}

void Screen_CreateAccount::submit_create_account()
{
    auto* tb_name = m_controls.find_as<cc::textbox>(TXT_ACCOUNT);
    auto* tb_pass = m_controls.find_as<cc::textbox>(TXT_PASSWORD);
    auto* tb_confirm = m_controls.find_as<cc::textbox>(TXT_CONFIRM);
    auto* tb_email = m_controls.find_as<cc::textbox>(TXT_EMAIL);

    bool ready = tb_name->is_valid() && tb_pass->is_valid()
              && tb_confirm->is_valid() && tb_email->is_valid();

    if (!ready) return;

    m_game->m_arrow_pressed = 0;

    m_game->m_account_name = tb_name->text();
    m_game->m_account_password = tb_pass->text();

    hb::net::CreateAccountRequest req{};
    req.header.msg_id = MsgId::RequestCreateNewAccount;
    req.header.msg_type = 0;
    hb::client::write_fixed_text(req.account_name, tb_name->text());
    hb::client::write_fixed_text(req.password, tb_pass->text());
    hb::client::write_fixed_text(req.email, tb_email->text());

    auto* p = reinterpret_cast<char*>(&req);
    m_game->m_pending_login_packet.assign(p, p + sizeof(req));

    m_game->login_link().open(m_game->m_log_server_addr, m_game->m_log_server_port);

    hb::client::change_game_mode(m_game, GameMode::Connecting);
}

bool Screen_CreateAccount::on_net_response(uint16_t response_type, char* data, uint32_t msg_size)
{
    switch (response_type) {
    case LogResMsg::NewAccountCreated:
        show_log_result(m_game, hb::client::login_return::main_menu, hb::client::login_message::account_created);
        return true;

    case LogResMsg::NewAccountFailed:
        show_log_result(m_game, hb::client::login_return::create_account, hb::client::login_message::account_failed, data, msg_size);
        return true;
    }
    return false;
}

void Screen_CreateAccount::on_render()
{
    const auto label_style = hb::shared::text::TextStyle::with_shadow(label_color)
        .with_weight(hb::shared::text::font_weight::semi_bold);
    auto help_style = hb::shared::text::TextStyle::from_color(help_color);

    // m_fit and the form's place are from this frame's on_update (or on_initialize on the frame the screen is switched in)
    hb::client::draw_front_end_backdrop(*m_game->m_Renderer, m_screen.picture(), m_fit);

    // The form on the tablet: kit title, labels, inset fields and rule; the controls draw the text and buttons
    const hb::client::panel_kit& kit = m_game->get_panel_kit();
    draw_title(kit, m_form_x + form_w / 2, m_form_y + title_y);
    const std::string_view labels[] = {
        hb::client::tr("ui.login.account"),
        hb::client::tr("ui.login.password"),
        hb::client::tr("ui.create_account.confirm"),
        hb::client::tr("ui.create_account.email"),
    };
    for (int i = 0; i < 4; i++)
    {
        const int y = m_form_y + field_y + field_step * i;
        hb::shared::text::draw_text(GameFont::Default, m_form_x + label_x, y + field_pad_y, labels[i],
            label_style);
        kit.inset({m_form_x + field_x, y, field_w, field_h}, {}, field_darken);
    }
    kit.rule(m_form_x + label_x, m_form_y + rule_y, form_w - 2 * label_x);

    m_controls.render();

    // Help text based on focused control: up to three lines under the rule, centred on the form
    int focused = m_controls.focused_id();
    auto help = [&](int line, std::string_view text) {
        hb::shared::text::draw_text_aligned(GameFont::Default, m_form_x, m_form_y + help_y + help_step * line, form_w, help_step,
            std::string(text).c_str(), help_style, hb::shared::text::Align::TopCenter);
    };

    switch (focused)
    {
    case TXT_ACCOUNT:
        help(0, hb::client::tr("ui.create_account.help.account.line_1"));
        help(1, hb::client::tr("ui.create_account.help.account.line_2"));
        break;
    case TXT_PASSWORD:
        help(0, hb::client::tr("ui.create_account.help.password"));
        help(1, hb::client::tr("ui.account.password_rule"));
        break;
    case TXT_CONFIRM:
        help(0, hb::client::tr("ui.create_account.help.confirm"));
        break;
    case TXT_EMAIL:
        help(0, hb::client::tr("ui.create_account.help.email.line_1"));
        help(1, hb::client::tr("ui.create_account.help.email.line_2"));
        help(2, hb::client::tr("ui.create_account.help.email.line_3"));
        break;
    case BTN_CREATE:
    {
        auto* tb_name = m_controls.find_as<cc::textbox>(TXT_ACCOUNT);
        auto* tb_pass = m_controls.find_as<cc::textbox>(TXT_PASSWORD);
        auto* tb_confirm = m_controls.find_as<cc::textbox>(TXT_CONFIRM);
        auto* tb_email = m_controls.find_as<cc::textbox>(TXT_EMAIL);

        int flag = 0;
        if (tb_pass->text() != tb_confirm->text())                    flag = 9;
        if (!hb::shared::credentials::is_valid_new_password(tb_pass->text())) flag = 7;
        if (!hb::shared::credentials::is_valid_new_name(tb_name->text())) flag = 6;
        if (!CMisc::is_valid_email(tb_email->text())) flag = 5;
        if (tb_confirm->text().empty())                               flag = 3;
        if (tb_pass->text().empty())                                  flag = 2;
        if (tb_name->text().empty())                                  flag = 1;

        switch (flag)
        {
        case 0: help(0, hb::client::tr("ui.create_account.help.create")); break;
        case 1: help(0, hb::client::tr("ui.create_account.error.account_required")); break;
        case 2: help(0, hb::client::tr("ui.create_account.error.password_required")); break;
        case 3: help(0, hb::client::tr("ui.create_account.error.confirm_required")); break;
        case 5: help(0, hb::client::tr("ui.create_account.error.email_required")); break;
        case 6:
            help(0, hb::client::tr("ui.create_account.error.account_invalid.line_1"));
            help(1, hb::client::tr("ui.create_account.error.account_invalid.line_2"));
            break;
        case 7:
            help(0, hb::client::tr("ui.create_account.error.password_invalid"));
            help(1, hb::client::tr("ui.account.password_rule"));
            break;
        case 9:
            help(0, hb::client::tr("ui.create_account.error.password_mismatch.line_1"));
            help(1, hb::client::tr("ui.create_account.error.password_mismatch.line_2"));
            help(2, hb::client::tr("ui.create_account.error.password_mismatch.line_3"));
            break;
        }
        break;
    }
    case BTN_CLEAR:
        help(0, hb::client::tr("ui.create_account.help.clear"));
        break;
    case BTN_CANCEL:
        help(0, hb::client::tr("ui.create_account.help.cancel"));
        break;
    }

    draw_version();
    draw_copyright();
}
