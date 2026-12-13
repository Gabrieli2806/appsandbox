/*
 * vm_toolbar_paint.h -- draws the VM window's floating toolbar in the style
 * of a WinUI command bar (Direct2D + DirectWrite).
 *
 * The toolbar window lets the system acrylic backdrop show through where
 * nothing is drawn: the picture is painted with premultiplied alpha into a
 * 32-bit bitmap and copied to the window, whose frame covers the whole
 * client area. With solid = TRUE (no backdrop on this Windows) the
 * background is painted opaque instead.
 */
#ifndef VM_TOOLBAR_PAINT_H
#define VM_TOOLBAR_PAINT_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TBP_LABEL,      /* text with an optional leading glyph (the VM's name) */
    TBP_STATUS,     /* small text with a coloured dot (frame rate, waiting) */
    TBP_DROPDOWN,   /* text button with a chevron (resolution) */
    TBP_BUTTON,     /* icon button; on = checked toggle (accent fill) */
    TBP_SEPARATOR,
    TBP_GRIP        /* the handle: a short line, the whole toolbar when collapsed */
} TbpKind;

typedef struct {
    RECT           rc;      /* device pixels, in the toolbar's client area */
    int            kind;    /* TbpKind */
    const wchar_t *text;    /* label text, or the glyph of a button */
    const wchar_t *glyph;   /* TBP_LABEL: glyph before the text, or NULL */
    BOOL           on;      /* TBP_BUTTON: checked */
    BOOL           hot;     /* pointer over it */
    BOOL           pressed; /* mouse button down on it */
    UINT32         dot;     /* TBP_STATUS: 0xRRGGBB of the dot, 0 = none */
} TbpItem;

/* Width in device pixels an item needs at this DPI (text measured with the
   fonts tbp_paint uses). */
int tbp_item_width(int kind, const wchar_t *text, const wchar_t *glyph, UINT dpi);

/* Paint the toolbar into dc (w x h device pixels). accent is 0xRRGGBB.
   FALSE when Direct2D is unavailable (the caller paints something plain). */
BOOL tbp_paint(HDC dc, int w, int h, UINT dpi, const TbpItem *items, int count,
               BOOL solid, UINT32 accent);

/* ---- Menu flyout (the toolbar's Display and More menus) ---- */

typedef enum { TBP_ROW_ITEM, TBP_ROW_SEPARATOR } TbpRowKind;

typedef struct {
    RECT           rc;       /* the whole row, device pixels */
    int            kind;     /* TbpRowKind */
    const wchar_t *text;
    const wchar_t *accel;    /* right-aligned key text ("F11"), or NULL */
    const wchar_t *glyph;    /* icon, or NULL */
    BOOL           checked;
    BOOL           enabled;
    BOOL           submenu;  /* draws a chevron */
    BOOL           hot;
} TbpMenuRow;

/* Height of a row in device pixels. */
int tbp_menu_row_height(int kind, UINT dpi);

/* Vertical padding above the first and below the last row. */
int tbp_menu_padding(UINT dpi);

/* Width the flyout needs for these rows. check_col / icon_col reserve the
   columns for check marks and icons (shared by every row, as in WinUI). */
int tbp_menu_width(const TbpMenuRow *rows, int count, BOOL check_col, BOOL icon_col, UINT dpi);

BOOL tbp_paint_menu(HDC dc, int w, int h, UINT dpi, const TbpMenuRow *rows, int count,
                    BOOL check_col, BOOL icon_col, BOOL solid);

/* ---- Dialog (a WinUI ContentDialog over the VM window) ---- */

typedef struct {
    const wchar_t *title;
    const wchar_t *text;        /* may hold line breaks */
    const wchar_t *primary;     /* the accent button, e.g. "Connect" */
    const wchar_t *secondary;   /* "Cancel", or NULL for a single button */
    int            hot;         /* 0 none, 1 primary, 2 secondary */
    int            pressed;     /* same */
    int            focus;       /* the button Enter presses: 1 or 2 */
} TbpDialog;

typedef struct {
    int  w, h;                  /* device pixels */
    RECT primary, secondary;    /* the buttons, for hit tests */
} TbpDialogLayout;

/* Size of the dialog and where its buttons are. */
void tbp_dialog_layout(const TbpDialog *dlg, UINT dpi, TbpDialogLayout *out);

BOOL tbp_paint_dialog(HDC dc, const TbpDialog *dlg, const TbpDialogLayout *lay, UINT dpi, UINT32 accent);

/* ---- Tooltip (WinUI ToolTip: dark, rounded, 12 px text, wraps at 320) ---- */

void tbp_tooltip_size(const wchar_t *text, UINT dpi, int *w, int *h);
BOOL tbp_paint_tooltip(HDC dc, int w, int h, UINT dpi, const wchar_t *text);

/* The accent colour WinUI uses for filled controls on a dark surface
   (the system accent's "light 2" shade), as 0xRRGGBB. */
UINT32 tbp_accent_color(void);

#ifdef __cplusplus
}
#endif

#endif
