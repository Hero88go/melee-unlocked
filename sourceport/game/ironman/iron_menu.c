/* The Ironman row in the VS Mode menu: its label picture and its words, as the Stage Builder row does them
 * (mexstages/stagebuilder_fork/sb_menu.c). The picture is baked by tools/bake_stagebuilder_label.py. */
#include <mu_native.h>
#include <melee/mn/forward.h>
#include <melee/mn/types.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/sislib.h>
#include <sysdolphin/baselib/tobj.h>
#include "ironman.h"
#include "iron_label_art.h"

void iron_menu_vs_label(HSD_JObj* label, int menu_kind, int selection)
{
    static HSD_ImageDesc image;
    HSD_DObj* dobj;
    if (label == NULL || menu_kind != MENU_KIND_VS || selection != SEL_VS_IRONMAN) return;
    for (dobj = label->u.dobj; dobj != NULL; dobj = dobj->next) {
        HSD_TObj* texture;
        if (dobj->mobj == NULL) continue;
        for (texture = dobj->mobj->tobj; texture != NULL; texture = texture->next) {
            HSD_ImageDesc* original = texture->imagedesc;
            if (original != NULL && original->width == MU_LABEL_W && original->height == MU_LABEL_H &&
                original->format == GX_TF_IA4) {
                image = *original;
                DISC_SET(image.image_ptr, iron_baked_label);
                texture->imagedesc = &image;
            }
        }
    }
}

void iron_menu_vs_describe(HSD_Text* text, int menu_kind, int selection)
{
    if (menu_kind == MENU_KIND_VS && selection == SEL_VS_IRONMAN)
        mu_slippi_menu_description(text, "Win with every fighter on your list.");
}
