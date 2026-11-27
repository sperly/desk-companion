/*
 * Calculator widget: a four-function calculator on the card. Works like a pocket
 * calculator: each operator applies the previous one (2 + 3 × 4 = 20).
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_widget.h"

#define ENTRY_MAX 14            /* characters, sign and point included */

#define K_DIV "\xC3\xB7"        /* ÷ */
#define K_MUL "\xC3\x97"        /* × */
#define K_SUB "\xE2\x88\x92"    /* − */
#define K_NEG "\xC2\xB1"        /* ± */

static const char *const KEYS[] = {
    "C", K_NEG, "%", K_DIV, "\n",
    "7", "8", "9", K_MUL, "\n",
    "4", "5", "6", K_SUB, "\n",
    "1", "2", "3", "+", "\n",
    "0", ".", "Del", "=", "",
};
#define KEY_EQUALS 19

static struct {
    double acc;                 /* left operand / last result */
    char op;                    /* pending: + - * /, or 0 */
    char entry[ENTRY_MAX + 2];  /* the number being typed, or the result shown */
    bool fresh;                 /* the next digit starts a new entry */
    bool error;
} s_c = { .entry = "0", .fresh = true };

static lv_obj_t *s_display, *s_expr;
static lv_style_t s_big;
static bool s_big_init;

static void style_update(void)
{
    const ui_theme_t *t = ui_theme_current();
    if (!s_big_init) {
        lv_style_init(&s_big);
        s_big_init = true;
    }
    lv_style_set_text_font(&s_big, ui_font(t->family, t->family == UI_SANS ? UI_LIGHT : UI_REGULAR, 64));
    lv_style_set_text_color(&s_big, lv_color_hex(t->text));
    lv_obj_report_style_change(&s_big);
}

static const char *op_text(char op)
{
    switch (op) {
    case '+': return "+";
    case '-': return K_SUB;
    case '*': return K_MUL;
    case '/': return K_DIV;
    default:  return "";
    }
}

/* A number as short text: up to 10 significant digits, exponent form when long. */
static void format(double v, char *out, size_t n)
{
    if (v == 0.0) {
        v = 0.0;                        /* no "-0" */
    }
    char tmp[40];
    snprintf(tmp, sizeof(tmp), "%.10g", v);
    if (strlen(tmp) > ENTRY_MAX) {
        snprintf(tmp, sizeof(tmp), "%.6g", v);      /* "1.23457e+20": at most 13 characters */
    }
    const size_t len = strlen(tmp) < n - 1 ? strlen(tmp) : n - 1;
    memcpy(out, tmp, len);
    out[len] = '\0';
}

static void show(const char *expr)
{
    if (!s_display) {
        return;
    }
    lv_label_set_text(s_display, s_c.error ? "Error" : s_c.entry);
    if (expr) {
        lv_label_set_text(s_expr, expr);
    }
}

static double apply(double a, char op, double b, bool *err)
{
    switch (op) {
    case '+': return a + b;
    case '-': return a - b;
    case '*': return a * b;
    case '/':
        if (b == 0.0) {
            *err = true;
            return 0.0;
        }
        return a / b;
    default:  return b;
    }
}

static void clear(void)
{
    memset(&s_c, 0, sizeof(s_c));
    strcpy(s_c.entry, "0");
    s_c.fresh = true;
}

static void key(const char *k)
{
    char expr[64] = "";
    char a[24], b[24];
    if (s_c.error && strcmp(k, "C") != 0) {
        clear();
    }
    if (strcmp(k, "C") == 0) {
        clear();
        show("");
        return;
    }
    if (k[0] >= '0' && k[0] <= '9') {
        if (s_c.fresh || strcmp(s_c.entry, "0") == 0) {
            s_c.entry[0] = '\0';
            s_c.fresh = false;
        }
        if (strlen(s_c.entry) < ENTRY_MAX) {
            strcat(s_c.entry, k);
        }
    } else if (strcmp(k, ".") == 0) {
        if (s_c.fresh) {
            strcpy(s_c.entry, "0");
            s_c.fresh = false;
        }
        if (!strchr(s_c.entry, '.') && strlen(s_c.entry) < ENTRY_MAX) {
            strcat(s_c.entry, ".");
        }
    } else if (strcmp(k, "Del") == 0) {
        if (!s_c.fresh) {
            size_t l = strlen(s_c.entry);
            s_c.entry[l ? l - 1 : 0] = '\0';
            if (!s_c.entry[0] || strcmp(s_c.entry, "-") == 0) {
                strcpy(s_c.entry, "0");
            }
        }
    } else if (strcmp(k, K_NEG) == 0) {
        if (strcmp(s_c.entry, "0") != 0) {
            if (s_c.entry[0] == '-') {
                memmove(s_c.entry, s_c.entry + 1, strlen(s_c.entry));
            } else if (strlen(s_c.entry) < ENTRY_MAX) {
                memmove(s_c.entry + 1, s_c.entry, strlen(s_c.entry) + 1);
                s_c.entry[0] = '-';
            }
        }
    } else if (strcmp(k, "%") == 0) {
        double v = strtod(s_c.entry, NULL) / 100.0;
        if (s_c.op == '+' || s_c.op == '-') {
            v *= s_c.acc;               /* 200 + 10 % = 220 */
        }
        format(v, s_c.entry, sizeof(s_c.entry));
        s_c.fresh = true;
    } else if (strcmp(k, "=") == 0) {
        if (s_c.op) {
            const double rhs = strtod(s_c.entry, NULL);
            format(s_c.acc, a, sizeof(a));
            format(rhs, b, sizeof(b));
            snprintf(expr, sizeof(expr), "%s %s %s =", a, op_text(s_c.op), b);
            s_c.acc = apply(s_c.acc, s_c.op, rhs, &s_c.error);
            s_c.op = 0;
            format(s_c.acc, s_c.entry, sizeof(s_c.entry));
            s_c.fresh = true;
            if (!isfinite(s_c.acc)) {
                s_c.error = true;
            }
        }
        show(expr);
        return;
    } else {
        const char op = strcmp(k, "+") == 0 ? '+' : strcmp(k, K_SUB) == 0 ? '-' : strcmp(k, K_MUL) == 0 ? '*' : '/';
        const double v = strtod(s_c.entry, NULL);
        if (s_c.op && !s_c.fresh) {
            s_c.acc = apply(s_c.acc, s_c.op, v, &s_c.error);
            format(s_c.acc, s_c.entry, sizeof(s_c.entry));
        } else if (!s_c.op) {
            s_c.acc = v;
        }
        s_c.op = op;
        s_c.fresh = true;
        format(s_c.acc, a, sizeof(a));
        snprintf(expr, sizeof(expr), "%s %s", a, op_text(op));
        show(expr);
        return;
    }
    show(NULL);
}

static void key_cb(lv_event_t *e)
{
    lv_obj_t *m = lv_event_get_target(e);
    const uint32_t id = lv_buttonmatrix_get_selected_button(m);
    const char *k = id == LV_BUTTONMATRIX_BUTTON_NONE ? NULL : lv_buttonmatrix_get_button_text(m, id);
    if (k) {
        key(k);
    }
}

static lv_obj_t *calc_create(lv_obj_t *parent)
{
    style_update();
    lv_obj_t *card = ui_card_create(parent);
    lv_obj_set_style_pad_gap(card, 4, 0);
    s_expr = ui_card_header(card, 0, "CALCULATOR", NULL);

    s_display = ui_label(card, &s_big, "0");
    lv_obj_set_width(s_display, lv_pct(100));
    lv_obj_set_style_text_align(s_display, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(s_display, LV_LABEL_LONG_MODE_CLIP);

    lv_obj_t *kb = lv_buttonmatrix_create(card);
    lv_obj_set_width(kb, lv_pct(100));
    lv_obj_set_flex_grow(kb, 1);
    lv_buttonmatrix_set_map(kb, KEYS);
    ui_keyboard_style(kb);
    lv_obj_add_style(kb, &g_st.btn_primary, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_style(kb, &g_st.badge_text, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_buttonmatrix_set_button_ctrl(kb, KEY_EQUALS, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(kb, key_cb, LV_EVENT_VALUE_CHANGED, NULL);
    show(NULL);
    return card;
}

static void calc_update(const char *topic, const void *data)
{
    if (strcmp(topic, "theme") == 0) {
        style_update();
    }
}

/* For the simulator's screenshots: press these keys. */
void calc_preview(const char *const *keys, int n)
{
    clear();
    for (int i = 0; i < n; i++) {
        key(keys[i]);
    }
}

static const ui_widget_t s_widget = {
    .name = "calc",
    .title = "Calculator",
    .description = "A simple calculator on the dashboard",
    .order = 100,
    .weight = 24,
    .min_w = 440,
    .max_w = 640,               /* wider keys look stretched */
    .default_off = true,
    .create = calc_create,
    .update = calc_update,
};
UI_WIDGET_REGISTER(s_widget)
