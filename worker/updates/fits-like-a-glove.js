export default {
  id: 'fits-like-a-glove', name: 'Fits Like a Glove', version: '0.8.2', time: 1796224477, tag: 'Engine',
  summary: 'Roblox UI properties that used to be kept but did nothing now really work, so menus and shops made for Roblox look and act right. And B15 characters go limp when they die instead of freezing on the spot.',
  items: [
    'AutomaticSize: labels grow to fit their text, and frames grow to fit what is inside them (with UIListLayout and UIPadding too)',
    'TextTruncate: text that is too long ends in "..." instead of spilling out of its box',
    'MaxVisibleGraphemes: show only the first letters, for typewriter text that types itself out',
    'Interactable: switch a button off so it cannot be pressed',
    'HoverImage and PressedImage: an ImageButton can change its picture when you point at it or press it',
    'ImageRectOffset and ImageRectSize: show one icon from a sprite sheet',
    'ScaleType Fit, Crop, Tile and Slice (with SliceCenter and SliceScale): pictures keep their shape, repeat, or stretch without blurry corners',
    'All of them are in the Properties panel, save with your game, and come across when you import a Roblox file',
    'B15 characters (and your own StarterCharacter) now fall over as a ragdoll when they die, in one piece, instead of standing there frozen',
  ],
};
