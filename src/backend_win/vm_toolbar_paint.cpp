/*
 * vm_toolbar_paint.cpp -- the VM window's toolbar, drawn like a WinUI
 * command bar. See vm_toolbar_paint.h.
 *
 * Colours are WinUI's dark-theme tokens (TextFillColorPrimary/Secondary,
 * SubtleFillColorSecondary/Tertiary, DividerStrokeColorDefault,
 * AccentFillColorDefault...). Sizes follow WinUI's command bar, one step
 * smaller so the bar covers little of the guest's screen (32 x 32 buttons,
 * 4 px corners, 14 px glyphs, Segoe UI Variable 13 px text).
 */

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <math.h>

#include "vm_toolbar_paint.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

#define SAFE_RELEASE(p) do { if (p) { (p)->Release(); (p) = nullptr; } } while (0)

static INIT_ONCE        g_once = INIT_ONCE_STATIC_INIT;
static ID2D1Factory    *g_d2d;
static IDWriteFactory  *g_dw;
static wchar_t          g_text_face[64] = L"Segoe UI";
static wchar_t          g_icon_face[64] = L"Segoe MDL2 Assets";

/* Sizes in DIPs. */
#define TBP_TEXT_DIP     13.0f
#define TBP_SMALL_DIP    12.0f
#define TBP_GLYPH_DIP    14.0f
#define TBP_CHEVRON_DIP  10.0f
#define TBP_PAD_DIP       8.0f
#define TBP_GAP_DIP       6.0f
#define TBP_BUTTON_DIP   32.0f
#define TBP_SEP_DIP       9.0f
#define TBP_RADIUS_DIP    4.0f
#define TBP_DOT_DIP       6.0f
#define TBP_GRIP_W_DIP   24.0f   /* the handle's line */
#define TBP_GRIP_H_DIP    3.0f

static BOOL has_family(IDWriteFontCollection *fc, const wchar_t *name)
{
    UINT32 index = 0;
    BOOL exists = FALSE;
    return fc && SUCCEEDED(fc->FindFamilyName(name, &index, &exists)) && exists;
}

static BOOL CALLBACK init_once(PINIT_ONCE, PVOID, PVOID *)
{
    IDWriteFontCollection *fc = nullptr;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory),
                                 nullptr, (void **)&g_d2d)))
        g_d2d = nullptr;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   (IUnknown **)&g_dw)))
        g_dw = nullptr;
    if (g_dw && SUCCEEDED(g_dw->GetSystemFontCollection(&fc, FALSE))) {
        if (has_family(fc, L"Segoe UI Variable Text"))
            wcscpy_s(g_text_face, ARRAYSIZE(g_text_face), L"Segoe UI Variable Text");
        if (has_family(fc, L"Segoe Fluent Icons"))
            wcscpy_s(g_icon_face, ARRAYSIZE(g_icon_face), L"Segoe Fluent Icons");
        fc->Release();
    }
    return TRUE;
}

static BOOL ready(void)
{
    InitOnceExecuteOnce(&g_once, init_once, nullptr, nullptr);
    return g_d2d && g_dw;
}

static float px(float dip, UINT dpi) { return dip * (float)(dpi ? dpi : 96) / 96.0f; }

static IDWriteTextFormat *make_format(BOOL icon, float size_px, DWRITE_FONT_WEIGHT weight,
                                      DWRITE_TEXT_ALIGNMENT align)
{
    IDWriteTextFormat *f = nullptr;
    if (FAILED(g_dw->CreateTextFormat(icon ? g_icon_face : g_text_face, nullptr, weight,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      size_px, L"", &f)))
        return nullptr;
    f->SetTextAlignment(align);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return f;
}

static float text_width(IDWriteTextFormat *f, const wchar_t *text)
{
    IDWriteTextLayout *l = nullptr;
    DWRITE_TEXT_METRICS m = {};
    if (!f || !text || !text[0]) return 0.0f;
    if (FAILED(g_dw->CreateTextLayout(text, (UINT32)wcslen(text), f, 4096.0f, 256.0f, &l)))
        return 0.0f;
    l->GetMetrics(&m);
    l->Release();
    return m.widthIncludingTrailingWhitespace;
}

static DWRITE_FONT_WEIGHT weight_of(int kind)
{
    return kind == TBP_LABEL ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
}

static float size_of(int kind, UINT dpi)
{
    return px(kind == TBP_STATUS ? TBP_SMALL_DIP : TBP_TEXT_DIP, dpi);
}

extern "C" int tbp_item_width(int kind, const wchar_t *text, const wchar_t *glyph, UINT dpi)
{
    float w = 0.0f;
    IDWriteTextFormat *f;
    if (kind == TBP_BUTTON) return (int)ceilf(px(TBP_BUTTON_DIP, dpi));
    if (kind == TBP_SEPARATOR) return (int)ceilf(px(TBP_SEP_DIP, dpi));
    if (!ready()) return (int)ceilf(px(120.0f, dpi));
    f = make_format(FALSE, size_of(kind, dpi), weight_of(kind), DWRITE_TEXT_ALIGNMENT_LEADING);
    w = text_width(f, text);
    SAFE_RELEASE(f);
    w += 2.0f * px(TBP_PAD_DIP, dpi);
    if (kind == TBP_LABEL && glyph && glyph[0]) w += px(TBP_GLYPH_DIP + TBP_GAP_DIP, dpi);
    if (kind == TBP_DROPDOWN) w += px(TBP_GAP_DIP + TBP_CHEVRON_DIP, dpi);
    if (kind == TBP_STATUS) w += px(TBP_DOT_DIP + TBP_GAP_DIP, dpi);
    return (int)ceilf(w);
}

static D2D1_COLOR_F rgba(UINT32 rgb, float a)
{
    return D2D1::ColorF((float)((rgb >> 16) & 0xFF) / 255.0f, (float)((rgb >> 8) & 0xFF) / 255.0f,
                        (float)(rgb & 0xFF) / 255.0f, a);
}

static D2D1_RECT_F rectf(const RECT &r)
{
    return D2D1::RectF((float)r.left, (float)r.top, (float)r.right, (float)r.bottom);
}

static void draw_text(ID2D1RenderTarget *rt, IDWriteTextFormat *f, const wchar_t *text,
                      D2D1_RECT_F r, ID2D1Brush *brush)
{
    if (!f || !text || !text[0]) return;
    rt->DrawText(text, (UINT32)wcslen(text), f, r, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

/* A 32-bit premultiplied bitmap the size of the window with a Direct2D
   target on it; canvas_end copies it to the window (alpha included, which
   is what lets the backdrop show through). */
struct Canvas {
    HDC                   mem;
    HBITMAP               bmp;
    HGDIOBJ               old;
    ID2D1DCRenderTarget  *rt;
    ID2D1SolidColorBrush *brush;
};

static BOOL canvas_begin(Canvas *c, HDC dc, int w, int h)
{
    BITMAPINFO bi = {};
    RECT bind = { 0, 0, w, h };
    void *bits = nullptr;
    ZeroMemory(c, sizeof(*c));
    if (w <= 0 || h <= 0 || !ready()) return FALSE;
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    c->mem = CreateCompatibleDC(dc);
    c->bmp = c->mem ? CreateDIBSection(c->mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!c->bmp) return FALSE;
    c->old = SelectObject(c->mem, c->bmp);
    {
        D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        if (FAILED(g_d2d->CreateDCRenderTarget(&p, &c->rt)) || FAILED(c->rt->BindDC(c->mem, &bind)))
            return FALSE;
    }
    if (FAILED(c->rt->CreateSolidColorBrush(rgba(0xFFFFFF, 1.0f), &c->brush))) return FALSE;
    c->rt->BeginDraw();
    c->rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return TRUE;
}

/* Finish drawing (when draw is TRUE), copy to dc and free everything. */
static BOOL canvas_end(Canvas *c, HDC dc, int w, int h, BOOL draw)
{
    BOOL ok = FALSE;
    if (draw && c->rt && SUCCEEDED(c->rt->EndDraw()))
        ok = BitBlt(dc, 0, 0, w, h, c->mem, 0, 0, SRCCOPY);
    SAFE_RELEASE(c->brush);
    SAFE_RELEASE(c->rt);
    if (c->old) SelectObject(c->mem, c->old);
    if (c->bmp) DeleteObject(c->bmp);
    if (c->mem) DeleteDC(c->mem);
    ZeroMemory(c, sizeof(*c));
    return ok;
}

extern "C" BOOL tbp_paint(HDC dc, int w, int h, UINT dpi, const TbpItem *items, int count,
                          BOOL solid, UINT32 accent)
{
    Canvas cv;
    ID2D1DCRenderTarget *rt;
    ID2D1SolidColorBrush *brush;
    IDWriteTextFormat *f_label = nullptr, *f_text = nullptr, *f_small = nullptr;
    IDWriteTextFormat *f_glyph = nullptr, *f_chevron = nullptr, *f_glyph_lead = nullptr;
    BOOL ok = FALSE;
    float radius = px(TBP_RADIUS_DIP, dpi), pad = px(TBP_PAD_DIP, dpi), gap = px(TBP_GAP_DIP, dpi);
    int i;

    if (!canvas_begin(&cv, dc, w, h)) { canvas_end(&cv, dc, w, h, FALSE); return FALSE; }
    rt = cv.rt;
    brush = cv.brush;

    f_label = make_format(FALSE, px(TBP_TEXT_DIP, dpi), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    f_text = make_format(FALSE, px(TBP_TEXT_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    f_small = make_format(FALSE, px(TBP_SMALL_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    f_glyph = make_format(TRUE, px(TBP_GLYPH_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    f_glyph_lead = make_format(TRUE, px(TBP_GLYPH_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    f_chevron = make_format(TRUE, px(TBP_CHEVRON_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);

    /* Over the system acrylic: a tint layer like WinUI's acrylic brushes
       (dark #2C2C2C, high luminosity opacity) so text stays readable over
       any picture. Without the backdrop: the flyout fallback colour. */
    rt->Clear(solid ? rgba(0x2C2C2C, 1.0f) : rgba(0x2C2C2C, 0.72f));

    for (i = 0; i < count; i++) {
        const TbpItem *it = &items[i];
        D2D1_RECT_F r = rectf(it->rc);
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, radius, radius);

        switch (it->kind) {
        case TBP_SEPARATOR: {
            float x = floorf((r.left + r.right) / 2.0f) + 0.5f, half = px(9.0f, dpi);
            float cy = (r.top + r.bottom) / 2.0f;
            brush->SetColor(rgba(0xFFFFFF, 0.0837f));
            rt->DrawLine(D2D1::Point2F(x, cy - half), D2D1::Point2F(x, cy + half), brush, 1.0f);
            break;
        }
        case TBP_LABEL: {
            D2D1_RECT_F t = r;
            t.left += pad;
            if (it->glyph && it->glyph[0]) {
                brush->SetColor(rgba(0xFFFFFF, 0.786f));
                draw_text(rt, f_glyph_lead, it->glyph, t, brush);
                t.left += px(TBP_GLYPH_DIP, dpi) + gap;
            }
            brush->SetColor(rgba(0xFFFFFF, 1.0f));
            draw_text(rt, f_label, it->text, t, brush);
            break;
        }
        case TBP_STATUS: {
            D2D1_RECT_F t = r;
            t.left += pad;
            if (it->dot) {
                float d = px(TBP_DOT_DIP, dpi), cy = (r.top + r.bottom) / 2.0f;
                brush->SetColor(rgba(it->dot, 1.0f));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(t.left + d / 2.0f, cy), d / 2.0f, d / 2.0f), brush);
                t.left += d + gap;
            }
            brush->SetColor(rgba(0xFFFFFF, 0.786f));
            draw_text(rt, f_small, it->text, t, brush);
            break;
        }
        case TBP_DROPDOWN:
        case TBP_BUTTON: {
            BOOL accent_fill = it->kind == TBP_BUTTON && it->on;
            if (accent_fill) {
                /* AccentFillColorDefault / Secondary (hover) / Tertiary (pressed). */
                brush->SetColor(rgba(accent, it->pressed ? 0.8f : it->hot ? 0.9f : 1.0f));
                rt->FillRoundedRectangle(rr, brush);
            } else if (it->pressed || it->hot) {
                /* SubtleFillColorTertiary (pressed) / Secondary (hover). */
                brush->SetColor(rgba(0xFFFFFF, it->pressed ? 0.0419f : 0.0605f));
                rt->FillRoundedRectangle(rr, brush);
            }
            if (accent_fill)
                brush->SetColor(rgba(0x000000, it->pressed ? 0.5f : 1.0f));   /* TextOnAccentFillColor */
            else
                brush->SetColor(rgba(0xFFFFFF, it->pressed ? 0.786f : 1.0f));
            if (it->kind == TBP_BUTTON) {
                draw_text(rt, f_glyph, it->text, r, brush);
            } else {
                D2D1_RECT_F t = r, c = r;
                t.left += pad;
                t.right -= pad + px(TBP_CHEVRON_DIP, dpi) + gap;
                draw_text(rt, f_text, it->text, t, brush);
                c.right -= pad;
                c.left = c.right - px(TBP_CHEVRON_DIP, dpi);
                brush->SetColor(rgba(0xFFFFFF, 0.786f));
                draw_text(rt, f_chevron, L"\xE70D", c, brush);   /* ChevronDown */
            }
            break;
        }
        case TBP_GRIP: {
            /* A short rounded line, like the grip of a WinUI flyout. */
            float gw = px(TBP_GRIP_W_DIP, dpi), gh = px(TBP_GRIP_H_DIP, dpi);
            float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
            D2D1_ROUNDED_RECT g = D2D1::RoundedRect(
                D2D1::RectF(cx - gw / 2.0f, cy - gh / 2.0f, cx + gw / 2.0f, cy + gh / 2.0f),
                gh / 2.0f, gh / 2.0f);
            brush->SetColor(rgba(0xFFFFFF, it->hot ? 1.0f : 0.786f));
            rt->FillRoundedRectangle(g, brush);
            break;
        }
        default:
            break;
        }
    }

    ok = canvas_end(&cv, dc, w, h, TRUE);
    SAFE_RELEASE(f_label);
    SAFE_RELEASE(f_text);
    SAFE_RELEASE(f_small);
    SAFE_RELEASE(f_glyph);
    SAFE_RELEASE(f_glyph_lead);
    SAFE_RELEASE(f_chevron);
    return ok;
}

/* ---- Menu flyout: WinUI MenuFlyout metrics (DIPs) ---- */
#define TBP_MENU_FONT_DIP     14.0f
#define TBP_MENU_GLYPH_DIP    16.0f
#define TBP_MENU_CHEVRON_DIP  12.0f
#define TBP_MENU_GAP_DIP       8.0f
#define TBP_MENU_ROW_DIP      36.0f   /* 32 px item + 2 px margin above and below */
#define TBP_MENU_SEP_DIP       9.0f
#define TBP_MENU_PAD_DIP       2.0f   /* presenter padding above / below */
#define TBP_MENU_INSET_DIP     4.0f   /* item margin left and right */
#define TBP_MENU_TEXT_PAD_DIP 12.0f
#define TBP_MENU_COL_DIP      28.0f   /* a 16 px glyph and 12 px of space */
#define TBP_MENU_ACCEL_GAP    24.0f
#define TBP_MENU_MIN_DIP     200.0f

extern "C" int tbp_menu_row_height(int kind, UINT dpi)
{
    return (int)ceilf(px(kind == TBP_ROW_SEPARATOR ? TBP_MENU_SEP_DIP : TBP_MENU_ROW_DIP, dpi));
}

extern "C" int tbp_menu_padding(UINT dpi)
{
    return (int)ceilf(px(TBP_MENU_PAD_DIP, dpi));
}

extern "C" int tbp_menu_width(const TbpMenuRow *rows, int count, BOOL check_col, BOOL icon_col, UINT dpi)
{
    IDWriteTextFormat *f;
    float text_w = 0.0f, accel_w = 0.0f, w;
    BOOL any_sub = FALSE;
    int i;
    if (!ready()) return (int)ceilf(px(TBP_MENU_MIN_DIP, dpi));
    f = make_format(FALSE, px(TBP_MENU_FONT_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    for (i = 0; i < count; i++) {
        float t;
        if (rows[i].kind != TBP_ROW_ITEM) continue;
        t = text_width(f, rows[i].text);
        if (t > text_w) text_w = t;
        t = text_width(f, rows[i].accel);
        if (t > accel_w) accel_w = t;
        if (rows[i].submenu) any_sub = TRUE;
    }
    SAFE_RELEASE(f);
    w = 2.0f * px(TBP_MENU_INSET_DIP + TBP_MENU_TEXT_PAD_DIP, dpi) + text_w;
    if (check_col) w += px(TBP_MENU_COL_DIP, dpi);
    if (icon_col) w += px(TBP_MENU_COL_DIP, dpi);
    if (accel_w > 0.0f) w += px(TBP_MENU_ACCEL_GAP, dpi) + accel_w;
    if (any_sub) w += px(TBP_MENU_ACCEL_GAP, dpi) + px(TBP_MENU_CHEVRON_DIP, dpi);
    if (w < px(TBP_MENU_MIN_DIP, dpi)) w = px(TBP_MENU_MIN_DIP, dpi);
    return (int)ceilf(w);
}

extern "C" BOOL tbp_paint_menu(HDC dc, int w, int h, UINT dpi, const TbpMenuRow *rows, int count,
                               BOOL check_col, BOOL icon_col, BOOL solid)
{
    Canvas cv;
    ID2D1DCRenderTarget *rt;
    ID2D1SolidColorBrush *brush;
    IDWriteTextFormat *f_text = nullptr, *f_accel = nullptr, *f_glyph = nullptr, *f_chevron = nullptr;
    float inset = px(TBP_MENU_INSET_DIP, dpi), tpad = px(TBP_MENU_TEXT_PAD_DIP, dpi);
    float col = px(TBP_MENU_COL_DIP, dpi), glyph = px(TBP_MENU_GLYPH_DIP, dpi);
    float radius = px(TBP_RADIUS_DIP, dpi), vmargin = px(2.0f, dpi);
    BOOL ok;
    int i;

    if (!canvas_begin(&cv, dc, w, h)) { canvas_end(&cv, dc, w, h, FALSE); return FALSE; }
    rt = cv.rt;
    brush = cv.brush;
    f_text = make_format(FALSE, px(TBP_MENU_FONT_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    f_accel = make_format(FALSE, px(TBP_MENU_FONT_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    f_glyph = make_format(TRUE, px(TBP_MENU_GLYPH_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    f_chevron = make_format(TRUE, px(TBP_MENU_CHEVRON_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);

    /* AcrylicBackgroundFillColorDefault is nearly opaque: menus read like
       solid surfaces with a hint of what is behind. */
    rt->Clear(solid ? rgba(0x2C2C2C, 1.0f) : rgba(0x2C2C2C, 0.86f));

    for (i = 0; i < count; i++) {
        const TbpMenuRow *r = &rows[i];
        D2D1_RECT_F rf = rectf(r->rc);
        float x;
        float fg_a = r->enabled ? 1.0f : 0.3628f;   /* TextFillColorPrimary / Disabled */

        if (r->kind == TBP_ROW_SEPARATOR) {
            float y = floorf((rf.top + rf.bottom) / 2.0f) + 0.5f;
            brush->SetColor(rgba(0xFFFFFF, 0.0837f));   /* DividerStrokeColorDefault */
            rt->DrawLine(D2D1::Point2F(rf.left, y), D2D1::Point2F(rf.right, y), brush, 1.0f);
            continue;
        }
        if (r->hot && r->enabled) {
            D2D1_RECT_F hb = D2D1::RectF(rf.left + inset, rf.top + vmargin, rf.right - inset, rf.bottom - vmargin);
            brush->SetColor(rgba(0xFFFFFF, 0.0605f));   /* SubtleFillColorSecondary */
            rt->FillRoundedRectangle(D2D1::RoundedRect(hb, radius, radius), brush);
        }
        x = rf.left + inset + tpad;
        if (check_col) {
            if (r->checked) {
                brush->SetColor(rgba(0xFFFFFF, fg_a));
                draw_text(rt, f_glyph, L"\xE73E", D2D1::RectF(x, rf.top, x + glyph, rf.bottom), brush);   /* CheckMark */
            }
            x += col;
        }
        if (icon_col) {
            if (r->glyph && r->glyph[0]) {
                brush->SetColor(rgba(0xFFFFFF, fg_a));
                draw_text(rt, f_glyph, r->glyph, D2D1::RectF(x, rf.top, x + glyph, rf.bottom), brush);
            }
            x += col;
        }
        {
            float right = rf.right - inset - tpad;
            if (r->submenu) {
                brush->SetColor(rgba(0xFFFFFF, r->enabled ? 0.786f : 0.3628f));
                draw_text(rt, f_chevron, L"\xE76C",   /* ChevronRight */
                          D2D1::RectF(right - px(TBP_MENU_CHEVRON_DIP, dpi), rf.top, right, rf.bottom), brush);
                right -= px(TBP_MENU_CHEVRON_DIP, dpi) + px(TBP_MENU_GAP_DIP, dpi);
            }
            if (r->accel && r->accel[0]) {
                brush->SetColor(rgba(0xFFFFFF, r->enabled ? 0.786f : 0.3628f));   /* TextFillColorSecondary */
                draw_text(rt, f_accel, r->accel, D2D1::RectF(x, rf.top, right, rf.bottom), brush);
            }
            brush->SetColor(rgba(0xFFFFFF, fg_a));
            draw_text(rt, f_text, r->text, D2D1::RectF(x, rf.top, right, rf.bottom), brush);
        }
    }

    ok = canvas_end(&cv, dc, w, h, TRUE);
    SAFE_RELEASE(f_text);
    SAFE_RELEASE(f_accel);
    SAFE_RELEASE(f_glyph);
    SAFE_RELEASE(f_chevron);
    return ok;
}

/* ---- Dialog: WinUI ContentDialog metrics (DIPs) ---- */
#define TBP_DLG_MIN_W      320.0f
#define TBP_DLG_MAX_W      548.0f
#define TBP_DLG_PAD         24.0f
#define TBP_DLG_TITLE_DIP   20.0f
#define TBP_DLG_BODY_DIP    14.0f
#define TBP_DLG_GAP         12.0f   /* title to text */
#define TBP_DLG_BTN_H       32.0f
#define TBP_DLG_BTN_GAP      8.0f
#define TBP_DLG_BAR_H       80.0f   /* the button strip: 24 + 32 + 24 */

static IDWriteTextFormat *make_wrapping(float size_px, DWRITE_FONT_WEIGHT weight)
{
    IDWriteTextFormat *f = make_format(FALSE, size_px, weight, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (f) {
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }
    return f;
}

/* Height (and widest line) of text wrapped to width. */
static void measure_wrapped(IDWriteTextFormat *f, const wchar_t *text, float width, float *w, float *h)
{
    IDWriteTextLayout *l = nullptr;
    DWRITE_TEXT_METRICS m = {};
    *w = 0.0f; *h = 0.0f;
    if (!f || !text || !text[0]) return;
    if (FAILED(g_dw->CreateTextLayout(text, (UINT32)wcslen(text), f, width, 8192.0f, &l))) return;
    l->GetMetrics(&m);
    l->Release();
    *w = m.widthIncludingTrailingWhitespace;
    *h = m.height;
}

struct DialogMetrics { float w, title_h, text_h; };

static void dialog_measure(const TbpDialog *dlg, UINT dpi, DialogMetrics *m)
{
    IDWriteTextFormat *ft = make_wrapping(px(TBP_DLG_TITLE_DIP, dpi), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    IDWriteTextFormat *fb = make_wrapping(px(TBP_DLG_BODY_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL);
    float pad = px(TBP_DLG_PAD, dpi), inner = px(TBP_DLG_MAX_W, dpi) - 2.0f * pad;
    float tw = 0.0f, bw = 0.0f, widest;
    measure_wrapped(ft, dlg->title, inner, &tw, &m->title_h);
    measure_wrapped(fb, dlg->text, inner, &bw, &m->text_h);
    widest = (tw > bw ? tw : bw) + 2.0f * pad;
    if (widest < px(TBP_DLG_MIN_W, dpi)) widest = px(TBP_DLG_MIN_W, dpi);
    if (widest > px(TBP_DLG_MAX_W, dpi)) widest = px(TBP_DLG_MAX_W, dpi);
    m->w = ceilf(widest);
    /* The text is laid out again at the final width when it is drawn; a
       narrower dialog only happens when every line already fits. */
    SAFE_RELEASE(ft);
    SAFE_RELEASE(fb);
}

extern "C" void tbp_dialog_layout(const TbpDialog *dlg, UINT dpi, TbpDialogLayout *out)
{
    DialogMetrics m = {};
    float pad, bar, btn_h, gap, bw, top, right;
    ZeroMemory(out, sizeof(*out));
    if (!dpi) dpi = 96;
    pad = px(TBP_DLG_PAD, dpi); bar = px(TBP_DLG_BAR_H, dpi);
    btn_h = px(TBP_DLG_BTN_H, dpi); gap = px(TBP_DLG_BTN_GAP, dpi);
    if (!ready()) {
        out->w = (int)px(420.0f, dpi);
        out->h = (int)px(220.0f, dpi);
    } else {
        dialog_measure(dlg, dpi, &m);
        out->w = (int)m.w;
        out->h = (int)ceilf(pad + m.title_h + px(TBP_DLG_GAP, dpi) + m.text_h + pad + bar);
    }
    /* Two buttons share the width; one button takes the right half. */
    bw = ((float)out->w - 2.0f * pad - gap) / 2.0f;
    top = (float)out->h - bar + (bar - btn_h) / 2.0f;
    right = (float)out->w - pad;
    if (dlg->secondary) {
        SetRect(&out->primary, (int)pad, (int)top, (int)(pad + bw), (int)(top + btn_h));
        SetRect(&out->secondary, (int)(right - bw), (int)top, (int)right, (int)(top + btn_h));
    } else {
        SetRect(&out->primary, (int)(right - bw), (int)top, (int)right, (int)(top + btn_h));
        SetRectEmpty(&out->secondary);
    }
}

static void dialog_button(ID2D1RenderTarget *rt, ID2D1SolidColorBrush *brush, IDWriteTextFormat *f,
                          const RECT &rc, const wchar_t *text, BOOL accent_fill, BOOL hot, BOOL pressed,
                          BOOL focus, UINT32 accent, UINT dpi)
{
    D2D1_RECT_F r = rectf(rc);
    float radius = px(4.0f, dpi);
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, radius, radius);
    if (accent_fill) {
        brush->SetColor(rgba(accent, pressed ? 0.8f : hot ? 0.9f : 1.0f));
        rt->FillRoundedRectangle(rr, brush);
        brush->SetColor(rgba(0x000000, pressed ? 0.5f : 1.0f));
    } else {
        /* ControlFillColorDefault / Secondary (hover) / Tertiary (pressed), ControlStrokeColorDefault. */
        brush->SetColor(rgba(0xFFFFFF, pressed ? 0.0326f : hot ? 0.0837f : 0.0605f));
        rt->FillRoundedRectangle(rr, brush);
        brush->SetColor(rgba(0xFFFFFF, 0.0698f));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f),
                                                   radius, radius), brush, 1.0f);
        brush->SetColor(rgba(0xFFFFFF, pressed ? 0.786f : 1.0f));
    }
    draw_text(rt, f, text, r, brush);
    if (focus) {
        /* Focus visual: a white ring just outside the button. */
        float o = px(3.0f, dpi);
        brush->SetColor(rgba(0xFFFFFF, 1.0f));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left - o, r.top - o, r.right + o, r.bottom + o),
                                                   radius + o, radius + o), brush, px(2.0f, dpi));
    }
}

extern "C" BOOL tbp_paint_dialog(HDC dc, const TbpDialog *dlg, const TbpDialogLayout *lay, UINT dpi, UINT32 accent)
{
    Canvas cv;
    ID2D1DCRenderTarget *rt;
    ID2D1SolidColorBrush *brush;
    IDWriteTextFormat *ft, *fb, *fbtn;
    DialogMetrics m = {};
    float pad = px(TBP_DLG_PAD, dpi), bar = px(TBP_DLG_BAR_H, dpi), inner, y;
    BOOL ok;

    if (!canvas_begin(&cv, dc, lay->w, lay->h)) { canvas_end(&cv, dc, lay->w, lay->h, FALSE); return FALSE; }
    rt = cv.rt;
    brush = cv.brush;
    ft = make_wrapping(px(TBP_DLG_TITLE_DIP, dpi), DWRITE_FONT_WEIGHT_SEMI_BOLD);
    fb = make_wrapping(px(TBP_DLG_BODY_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL);
    fbtn = make_format(FALSE, px(TBP_DLG_BODY_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    inner = (float)lay->w - 2.0f * pad;
    measure_wrapped(ft, dlg->title, inner, &m.w, &m.title_h);

    /* ContentDialog: the content on SolidBackgroundFillColorTertiary's
       neighbour (#2B2B2B), the button strip on #202020 under a hairline. */
    rt->Clear(rgba(0x2B2B2B, 1.0f));
    brush->SetColor(rgba(0x202020, 1.0f));
    rt->FillRectangle(D2D1::RectF(0.0f, (float)lay->h - bar, (float)lay->w, (float)lay->h), brush);
    brush->SetColor(rgba(0x000000, 0.2f));
    rt->DrawLine(D2D1::Point2F(0.0f, (float)lay->h - bar + 0.5f),
                 D2D1::Point2F((float)lay->w, (float)lay->h - bar + 0.5f), brush, 1.0f);

    y = pad;
    brush->SetColor(rgba(0xFFFFFF, 1.0f));
    if (ft && dlg->title)
        rt->DrawText(dlg->title, (UINT32)wcslen(dlg->title), ft,
                     D2D1::RectF(pad, y, pad + inner, y + m.title_h), brush);
    y += m.title_h + px(TBP_DLG_GAP, dpi);
    if (fb && dlg->text)
        rt->DrawText(dlg->text, (UINT32)wcslen(dlg->text), fb,
                     D2D1::RectF(pad, y, pad + inner, (float)lay->h - bar - pad + 1.0f), brush);

    dialog_button(rt, brush, fbtn, lay->primary, dlg->primary, TRUE, dlg->hot == 1, dlg->pressed == 1,
                  dlg->focus == 1, accent, dpi);
    if (dlg->secondary)
        dialog_button(rt, brush, fbtn, lay->secondary, dlg->secondary, FALSE, dlg->hot == 2, dlg->pressed == 2,
                      dlg->focus == 2, accent, dpi);

    ok = canvas_end(&cv, dc, lay->w, lay->h, TRUE);
    SAFE_RELEASE(ft);
    SAFE_RELEASE(fb);
    SAFE_RELEASE(fbtn);
    return ok;
}

/* ---- Tooltip: WinUI ToolTip metrics (DIPs) ---- */
#define TBP_TIP_TEXT_DIP   12.0f
#define TBP_TIP_MAX_W     320.0f
#define TBP_TIP_PAD_X       9.0f
#define TBP_TIP_PAD_TOP     6.0f
#define TBP_TIP_PAD_BOTTOM  8.0f

extern "C" void tbp_tooltip_size(const wchar_t *text, UINT dpi, int *w, int *h)
{
    IDWriteTextFormat *f;
    float tw = 0.0f, th = 0.0f;
    if (!dpi) dpi = 96;
    *w = (int)px(120.0f, dpi);
    *h = (int)px(28.0f, dpi);
    if (!ready() || !text || !text[0]) return;
    f = make_wrapping(px(TBP_TIP_TEXT_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL);
    measure_wrapped(f, text, px(TBP_TIP_MAX_W - 2.0f * TBP_TIP_PAD_X, dpi), &tw, &th);
    SAFE_RELEASE(f);
    *w = (int)ceilf(tw + 2.0f * px(TBP_TIP_PAD_X, dpi));
    *h = (int)ceilf(th + px(TBP_TIP_PAD_TOP + TBP_TIP_PAD_BOTTOM, dpi));
}

extern "C" BOOL tbp_paint_tooltip(HDC dc, int w, int h, UINT dpi, const wchar_t *text)
{
    Canvas cv;
    IDWriteTextFormat *f;
    BOOL ok;
    if (!canvas_begin(&cv, dc, w, h)) { canvas_end(&cv, dc, w, h, FALSE); return FALSE; }
    /* ToolTip on dark: SystemFillColorSolidNeutralBackground (#2C2C2C) and
       the text at TextFillColorPrimary; the window's own corners and shadow
       come from DWM (small rounded corners). */
    cv.rt->Clear(rgba(0x2C2C2C, 1.0f));
    f = make_wrapping(px(TBP_TIP_TEXT_DIP, dpi), DWRITE_FONT_WEIGHT_NORMAL);
    cv.brush->SetColor(rgba(0xFFFFFF, 1.0f));
    if (f && text)
        cv.rt->DrawText(text, (UINT32)wcslen(text), f,
                        D2D1::RectF(px(TBP_TIP_PAD_X, dpi), px(TBP_TIP_PAD_TOP, dpi),
                                    (float)w - px(TBP_TIP_PAD_X, dpi), (float)h), cv.brush);
    ok = canvas_end(&cv, dc, w, h, TRUE);
    SAFE_RELEASE(f);
    return ok;
}

extern "C" UINT32 tbp_accent_color(void)
{
    /* AccentPalette: eight RGBA entries from lightest to darkest; [1] is
       "light 2", the shade WinUI fills accent controls with in dark mode. */
    BYTE pal[32];
    DWORD size = sizeof(pal), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, &type, pal, &size) == ERROR_SUCCESS &&
        size >= 8)
        return ((UINT32)pal[4] << 16) | ((UINT32)pal[5] << 8) | pal[6];
    return 0x60CDFF;
}
