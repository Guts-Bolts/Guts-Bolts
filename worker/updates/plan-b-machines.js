export default {
  id: 'plan-b-machines', name: 'Plan B Machines', version: '0.8.4', time: 1798662600, tag: 'Fix',
  summary: 'Builds stop waiting for the home PC: when it\'s off, GitHub\'s own computers do the work.',
  items: [
    'The Windows and Linux builds check first whether the home PC is online, and use GitHub\'s computers when it isn\'t',
    'The home-PC-only Windows build is skipped while the PC is off, instead of sitting in the queue forever',
    'Builds on GitHub\'s computers install Rust themselves, the same as pull request builds',
  ],
};
