#pragma once
// The Guts&Bolts design values, shared with the website (website/app/tokens.css).
// Made by tools/design/tokens.mjs from design/tokens.json. Do not edit: change
// design/tokens.json and run `node tools/design/tokens.mjs` (docs/design-match.md).
// The Player's colours (core/Brand.h) are built from these, so the app and the site match.

namespace BrandTokens {

struct Rgba { int r, g, b; float a; };

// --- Light (the site's default look) --------------------------------------------------
inline constexpr Rgba gbRed          { 225,  29,  42, 1.0f };   // --gb-red: #e11d2a
inline constexpr Rgba gbRed2         { 179,  18,  29, 1.0f };   // --gb-red-2: #b3121d
inline constexpr Rgba gbRedSoft      { 225,  29,  42, 0.1f };   // --gb-red-soft: rgba(225, 29, 42, .1)
inline constexpr Rgba blue           { 225,  29,  42, 1.0f };   // --blue: #e11d2a
inline constexpr Rgba blueDark       { 179,  18,  29, 1.0f };   // --blue-dark: #b3121d
inline constexpr Rgba link           { 200,  20,  31, 1.0f };   // --link: #c8141f
inline constexpr Rgba red            { 220,  38,  38, 1.0f };   // --red: #dc2626
inline constexpr Rgba green          {  22, 163,  74, 1.0f };   // --green: #16a34a
inline constexpr Rgba greenDark      {  21, 128,  61, 1.0f };   // --green-dark: #15803d
inline constexpr Rgba panel          { 255, 255, 255, 1.0f };   // --panel: #ffffff
inline constexpr Rgba panel2         { 246, 247, 249, 1.0f };   // --panel2: #f6f7f9
inline constexpr Rgba stripe         { 250, 250, 251, 1.0f };   // --stripe: #fafafb
inline constexpr Rgba text           {  21,  23,  28, 1.0f };   // --text: #15171c
inline constexpr Rgba muted          { 107, 114, 128, 1.0f };   // --muted: #6b7280
inline constexpr Rgba line           { 229, 231, 235, 1.0f };   // --line: #e5e7eb
inline constexpr Rgba lineStrong     { 209, 213, 219, 1.0f };   // --line-strong: #d1d5db
inline constexpr Rgba bg             { 242, 243, 245, 1.0f };   // --bg: #f2f3f5
inline constexpr Rgba gold           { 180,  83,   9, 1.0f };   // --gold: #b45309
inline constexpr Rgba bar1           { 236,  42,  53, 1.0f };   // --bar-1: #ec2a35
inline constexpr Rgba bar2           { 200,  20,  31, 1.0f };   // --bar-2: #c8141f
inline constexpr Rgba bar3           { 161,  15,  25, 1.0f };   // --bar-3: #a10f19
inline constexpr Rgba nav1           { 161,  15,  25, 1.0f };   // --nav-1: #a10f19
inline constexpr Rgba nav2           { 143,  13,  22, 1.0f };   // --nav-2: #8f0d16

// --- Dark (the site's dark mode; the Player's in-game menus and overlays) ---------------
inline constexpr Rgba darkBlue       { 240,  65,  76, 1.0f };   // --blue: #f0414c
inline constexpr Rgba darkBlueDark   { 200,  30,  42, 1.0f };   // --blue-dark: #c81e2a
inline constexpr Rgba darkLink       { 255, 123, 130, 1.0f };   // --link: #ff7b82
inline constexpr Rgba darkGbRedSoft  { 240,  65,  76, 0.16f };   // --gb-red-soft: rgba(240, 65, 76, .16)
inline constexpr Rgba darkPanel      {  22,  25,  31, 1.0f };   // --panel: #16191f
inline constexpr Rgba darkPanel2     {  29,  33,  41, 1.0f };   // --panel2: #1d2129
inline constexpr Rgba darkStripe     {  26,  29,  36, 1.0f };   // --stripe: #1a1d24
inline constexpr Rgba darkText       { 236, 238, 242, 1.0f };   // --text: #eceef2
inline constexpr Rgba darkMuted      { 155, 163, 175, 1.0f };   // --muted: #9ba3af
inline constexpr Rgba darkLine       {  42,  47,  57, 1.0f };   // --line: #2a2f39
inline constexpr Rgba darkLineStrong {  58,  64,  76, 1.0f };   // --line-strong: #3a404c
inline constexpr Rgba darkBg         {  12,  14,  18, 1.0f };   // --bg: #0c0e12
inline constexpr Rgba darkGold       { 245, 185,  66, 1.0f };   // --gold: #f5b942

// --- Corners ----------------------------------------------------------------------------
inline constexpr float radiusLg       = 20.0f;   // --r-lg: 20px
inline constexpr float radiusMd       = 14.0f;   // --r-md: 14px
inline constexpr float radiusSm       = 10.0f;   // --r-sm: 10px

// --- The frame (the site's wide.css and bars): the page is as wide as the window up to
// layoutPageWidth, with side gaps of layoutGutterVw % of the width, kept between
// layoutGutterMin and layoutGutterMax; the red bar and the tab strip's heights.
inline constexpr float layoutPageWidth    = 2200.0f;
inline constexpr float layoutGutterMin    = 12.0f;
inline constexpr float layoutGutterVw     = 2.2f;
inline constexpr float layoutGutterMax    = 44.0f;
inline constexpr float layoutPageTop      = 22.0f;
inline constexpr float layoutBarHeight    = 64.0f;
inline constexpr float layoutNavHeight    = 48.0f;

} // namespace BrandTokens
