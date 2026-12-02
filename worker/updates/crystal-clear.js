export default {
  id: 'crystal-clear', name: 'Crystal Clear', version: '0.8.2', time: 1795677850, tag: 'Engine',
  summary: 'A big graphics clean-up: the strange spots, stripes and shimmer in lighting and on water are gone, and light, sky and water act more like the real thing.',
  items: [
    'Shadows have smooth edges with no stair-steps or crawling dots, and stay sharp up close on every surface',
    'Lamp light no longer leaks under walls, and bounced light no longer shines through the thing it bounced off',
    'No more blocky patterns far from the middle of big maps, and no colour stripes in skies and smooth walls',
    'Shiny curved and bumpy things no longer sparkle and flicker; corners darken only the sky light, like real shade',
    'Water gets the same sun and sky light as everything else, so pools at sunset match the sunset instead of glowing blue',
    'Shadows fall properly on water, ripples are smooth with no square grid, and the light patterns on pool floors are a real net of lines',
    'The sun glint on water stays steady instead of flickering in blocks, and water reflections fade softly at their edges',
    'New film-like colours (Lighting.ToneMapper = "AgX"): very bright colours fade to white like a camera, with "ACES" (the old look) and "Neutral" to pick from',
    'Shiny surfaces reflect the right amount for how rough they are, and bloom glows smoothly without flicker',
    'Real air (Lighting.PhysicalSky): the sky is brighter and whiter round the sun, glows along the horizon at sunset and is deeper blue away from it, and the sun has a softer edge',
    'Water glows in its own colour where the sun shines through ripples and waves, foam lingers after a wave breaks, and lines of foam wash up the shore',
  ],
};
