export default {
  id: 'web-player-data-size', title: 'Smaller web Player download', status: 'done', version: '0.8.4', pr: 601, time: 1798697000,
  text: 'The web Player stops packing the catalog item files into its download (the servers build them in), so it goes from about 26 MB to about 10 MB and stays under the 25 MB per-file limit of the web host. A test keeps it under 20 MB.',
};
