# The Player always looks like the website

Guts&Bolts has one look. The website (gutsandbolts.net) and the Player app (Windows,
Mac, Linux, Android, iOS, VR) must always look the same: the same colours, corners,
buttons, cards and layout. When you change one, change the other in the same pull
request.

## One set of design values

The colours (light and dark), corner sizes and the page frame (page width, side gaps,
bar heights) live in **`design/tokens.json`**.
Nothing else is the source of truth.

`node tools/design/tokens.mjs` makes two files from it:

| Made file | Used by |
|---|---|
| `website/app/tokens.css` | the site (`app/index.html` and the front page load it before `polish.css`) as CSS variables: `--gb-red`, `--panel`, `--text`, `--line`, `--r-md`... |
| `src/core/BrandTokens.h` | the Player: `src/core/Brand.h` builds `Brand::kRed`, `kPanel`, `kInk`, `kLine`, `kRadiusMd`... from it, and `src/player/SiteUi.h` uses those |

To change a colour or a corner:

1. Edit `design/tokens.json`.
2. Run `node tools/design/tokens.mjs` (it rewrites both files).
3. Commit all three.

Never edit `tokens.css` or `BrandTokens.h` by hand, and never set a shared token again
on `:root` in another stylesheet, or type a token's colour into `Brand.h` again.
`worker/test/design-tokens.test.mjs` fails if any of that happens, so the two can't
drift apart.

## Checking it by eye

Every Linux build takes pictures of the Player's main pages (home, login, games,
catalog, create, Bolts, people, groups, forum, friends, avatar, settings) and uploads
them as the **player-look** artifact (`tools/look/player-screenshots.sh`). Put them
next to the same pages of the site at 1280x720 before you say a change matches.

On a Linux machine with the build libraries you can take them yourself:
`xvfb-run -a -s "-screen 0 1280x720x24" tools/look/player-screenshots.sh build/GutsAndBoltsPlayer look`
(the pictures are PPM files, whatever their name says).

## What maps to what

| Site | Player |
|---|---|
| `--gb-red`, `--blue` (red buttons, active tab) | `Brand::kRed` |
| `--gb-red-2` | `Brand::kRedDark` |
| `--link` | `Brand::kLink` |
| `--green` (Play, Claim, Sign Up) | `Brand::kGreen` |
| `--panel` (page box, cards) | `Brand::kPanel` |
| `--panel2` (hovered rows, soft buttons) | `Brand::kPanel2` |
| `--bg` (behind the page box) | `Brand::kPageBg` |
| `--text` / `--muted` | `Brand::kInk` / `Brand::kMuted` |
| `--line` / `--line-strong` | `Brand::kLine` / `Brand::kLineStrong` |
| dark `--panel`, `--panel2`, `--bg`, `--text`, `--muted`, `--line` | `Brand::kDarkBg`, `kDarkBg2`, `kDarkDeep`, `kDarkText`, `kDarkMuted`, `kDarkLine` |
| `--r-lg`, `--r-md`, `--r-sm` | `Brand::kRadiusLg`, `kRadiusMd`, `kRadiusSm` |
| `--bar-1` to `--bar-3` (the red top bar), `--nav-1`, `--nav-2` (the tab strip) | `Brand::kBarLeft`, `kBarRight`, `kNavTop`, `kNavBottom` |
| the frame: `--gb-page-width`, `--gb-gutter`, `--gb-page-top`, `--gb-bar-height`, `--gb-nav-height` | `BrandTokens::layoutPageWidth`, `layoutGutterMin/Vw/Max`, `layoutPageTop`, `layoutBarHeight`, `layoutNavHeight` (the Player's page frame in `PlayerApp.cpp`) |
| `--gb-display` (Plus Jakarta Sans, headings) | `Brand::headFont`, `Brand::heading()` (`src/core/BrandFonts.h`) |
| `.tabs .btn` (pill tabs), `h2 a` ("See all »") | `Classic::tab()`, `Classic::seeAll()` (`src/player/SiteUi.h`) |
| `.box` with an `h2` title strip | `Classic::beginBox()` / `Classic::endBox()` |
| popup backdrop (`.gb-modal` behind a dialog) | `Classic::dimBackdrop()`, then the window with `Brand::kRadiusLg` corners |
| the top bar's search box (`.topsearch`) and `#/search` | `PlayerApp::drawTopSearch()` and `drawSearch()` (`src/player/PlayerSocial.cpp`), the same `search.all` request |
