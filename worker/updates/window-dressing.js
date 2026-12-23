export default {
  id: 'window-dressing', name: 'Window Dressing', time: 1797984266, tag: 'Engine',
  summary: 'The game UI got a makeover: a better-looking player list, health bar, hotbar, chat and messages, six ready-made themes, and lots of ways for game makers to change them.',
  items: [
    'New Modern look for the built-in game UI: rounded dark panels with the red accent, soft shadows and bold, easy-to-read words',
    'The player list (leaderboard) is a proper card now: a title bar with how many players there are, small column names, your own row highlighted, team headings, and it scrolls when there are lots of players',
    'The health bar has a heart, slides smoothly when you get hurt (with a pale bit that drains after it) and pulses red when you are nearly dead',
    'Words grow on big screens, so the UI never looks tiny on a big monitor',
    'Big messages from games no longer cover the player list: they move under it',
    'Six themes to pick from: Modern, Classic (the old look, exactly), Glass, Neon, Light and Arcade',
    'Game makers can change the accent, panel and text colours, how see-through and round the boxes are, the text size and bold, and move the player list and health bar to another corner (or the health bar to just above the hotbar)',
    'In Studio: Player panel > Game UI look, with a little picture of each theme to click',
    'The UI Designer can show the built-in health bar, player list and hotbar on every screen size, and outlines your own boxes in red when they sit underneath them',
    'Scripts: StarterGui:SetCore("CoreUiTheme", "Neon") and StarterGui:SetCore("CoreUiStyle", { ... }), with GetCore to read them back',
    'Old games keep their player list colours, and the chat box follows the theme too',
  ],
};
