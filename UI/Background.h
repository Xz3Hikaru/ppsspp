#pragma once

#include "Common/File/Path.h"
#include "Common/Math/lin/vec3.h"

class UIContext;
namespace Draw { class Texture; }

extern Path boot_filename;
extern Path boot_mountIso;

void UIBackgroundInit(UIContext &dc);
void UIBackgroundShutdown();
Draw::Texture *ZetaChannelLogo(UIContext &dc);
Draw::Texture *ZetaPadTexture(UIContext &dc, int index);
Draw::Texture *ZetaPadBgTexture(UIContext &dc);
void ZetaPadBgReload();
void DrawGameBackground(UIContext &dc, const Path &gamePath, Lin::Vec3 focus, float alpha);
void DrawBackground(UIContext &dc, float alpha, Lin::Vec3 focus);
void DrawBackgroundTexture(UIContext &dc, Draw::Texture *texture, Lin::Vec3 focus, float alpha);

uint32_t GetBackgroundColorWithAlpha(const UIContext &dc);
