export default {
  id: 'locked-doors', name: 'Locked Doors', version: '0.8.2', time: 1796140000, tag: 'Website',
  summary: 'Your account is harder to take over: getting into your email is no longer enough, and support tickets can no longer hand an account to whoever asks.',
  items: [
    'If you use an authenticator app, "Forgot password" now asks for a code from the app as well as the one from your email',
    'Changing or removing your email now always needs your password (and your authenticator code if you use one), so someone on a device you left logged in can\'t lock you out',
    'Support tickets no longer get a reset code: when staff OK a reset, only the browser that sent the ticket can pick a new password, and no code is kept anywhere',
    'Staff can only OK a reset for accounts with no other way back (no email, no authenticator app, no recovery key), and must write down why they\'re sure it\'s the owner',
  ],
};
