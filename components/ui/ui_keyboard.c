/*
 * On-screen keyboard (ui_keyboard_create in ui_widget.h): digits and letters, capitals,
 * and a layer of symbols, typing into one text area. Used by the generated settings
 * sheets and by sheets of their own (Wi-Fi password, NTP server).
 */

#include <string.h>

#include "ui_internal.h"

enum { LAYER_LOWER, LAYER_UPPER, LAYER_SYMBOLS, LAYER_N };

/* Every layer has the same 45 keys in 5 rows, so the special keys keep their index. */
#define MAP_N       50          /* 45 keys, 4 "\n" and the closing "" */
#define ID_DEL      10
#define ID_CASE     31          /* ABC / abc on the letter layers, a symbol on the other */
#define ID_LAYER    42          /* #+= / abc */
#define ID_SPACE    43
#define ID_ACTION   44
#define ACTION      "\x01"      /* replaced by the action key's label */

static const char *const TEMPLATE[LAYER_N][MAP_N] = {
    [LAYER_LOWER] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Del", "\n",
        "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
        "a", "s", "d", "f", "g", "h", "j", "k", "l", "@", "\n",
        "ABC", "z", "x", "c", "v", "b", "n", "m", ".", "_", "-", "\n",
        "#+=", " ", ACTION, "",
    },
    [LAYER_UPPER] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Del", "\n",
        "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
        "A", "S", "D", "F", "G", "H", "J", "K", "L", "@", "\n",
        "abc", "Z", "X", "C", "V", "B", "N", "M", ".", "_", "-", "\n",
        "#+=", " ", ACTION, "",
    },
    [LAYER_SYMBOLS] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Del", "\n",
        "!", "\"", "#", "$", "%", "&", "'", "(", ")", "*", "\n",
        "+", ",", "/", ":", ";", "<", "=", ">", "?", "@", "\n",
        "[", "\\", "]", "^", "`", "{", "|", "}", "~", "_", "-", "\n",
        "abc", " ", ACTION, "",
    },
};

typedef struct {
    const char *map[LAYER_N][MAP_N];
    int layer;
    lv_obj_t *target;
    void (*on_action)(void *ctx);
    void *ctx;
} keyboard_t;

static void set_layer(lv_obj_t *kb, keyboard_t *k, int layer)
{
    k->layer = layer;
    lv_buttonmatrix_set_map(kb, k->map[layer]);
    lv_buttonmatrix_set_button_width(kb, ID_DEL, 2);
    lv_buttonmatrix_set_button_width(kb, ID_CASE, layer == LAYER_SYMBOLS ? 1 : 2);
    lv_buttonmatrix_set_button_width(kb, ID_LAYER, 2);
    lv_buttonmatrix_set_button_width(kb, ID_SPACE, 5);
    lv_buttonmatrix_set_button_width(kb, ID_ACTION, 3);
}

static void key_cb(lv_event_t *e)
{
    lv_obj_t *kb = lv_event_get_target(e);
    keyboard_t *k = lv_event_get_user_data(e);
    const uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) {
        return;
    }
    if (id == ID_ACTION) {
        if (k->on_action) {
            k->on_action(k->ctx);
        }
        return;
    }
    if (id == ID_LAYER) {
        set_layer(kb, k, k->layer == LAYER_SYMBOLS ? LAYER_LOWER : LAYER_SYMBOLS);
        return;
    }
    if (id == ID_CASE && k->layer != LAYER_SYMBOLS) {
        set_layer(kb, k, k->layer == LAYER_UPPER ? LAYER_LOWER : LAYER_UPPER);
        return;
    }
    if (!k->target) {
        return;
    }
    if (id == ID_DEL) {
        lv_textarea_delete_char(k->target);
    } else {
        lv_textarea_add_text(k->target, lv_buttonmatrix_get_button_text(kb, id));
    }
    lv_obj_add_state(k->target, LV_STATE_FOCUSED);     /* the key press may have taken it */
}

static void delete_cb(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

lv_obj_t *ui_keyboard_create(lv_obj_t *parent, const char *action, void (*on_action)(void *ctx), void *ctx)
{
    keyboard_t *k = lv_malloc_zeroed(sizeof(*k));
    LV_ASSERT_MALLOC(k);
    for (int l = 0; l < LAYER_N; l++) {
        for (int i = 0; i < MAP_N; i++) {
            const char *t = TEMPLATE[l][i];
            k->map[l][i] = t && strcmp(t, ACTION) == 0 ? action : t;
        }
    }
    k->on_action = on_action;
    k->ctx = ctx;

    lv_obj_t *kb = lv_buttonmatrix_create(parent);
    lv_obj_remove_flag(kb, LV_OBJ_FLAG_CLICK_FOCUSABLE);   /* keep the field focused */
    set_layer(kb, k, LAYER_LOWER);
    ui_keyboard_style(kb);
    lv_obj_add_event_cb(kb, key_cb, LV_EVENT_VALUE_CHANGED, k);
    lv_obj_add_event_cb(kb, delete_cb, LV_EVENT_DELETE, k);
    lv_obj_set_user_data(kb, k);
    return kb;
}

void ui_keyboard_set_target(lv_obj_t *kb, lv_obj_t *ta)
{
    keyboard_t *k = kb ? lv_obj_get_user_data(kb) : NULL;
    if (!k) {
        return;
    }
    if (k->target != ta) {
        set_layer(kb, k, LAYER_LOWER);
    }
    k->target = ta;
}
