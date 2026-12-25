# The Guts&Bolts Discord bot

The bot does four things. Each one stays off until its settings are added, so nothing
changes in Discord until the team turns it on.

| What | File | Costs |
| --- | --- | --- |
| Discord dev log and announcements become Press posts | `worker/discord-press.js` | Free |
| People link their Guts&Bolts account, and get roles by themselves | `worker/discord-link.js` | Free |
| `/verify` in the Discord server | `worker/discord-link.js` | Free |
| The bot shows as online all the time (green dot) | `worker/discord-gateway.js` | Durable Object time, see below |

All of it runs on the Cloudflare Worker that already runs the website. No computer has to stay on.

## Roles it gives

Only the roles you list in `DISCORD_ROLES` are ever touched. Any other role in the server is left alone.

| Kind | Who gets it |
| --- | --- |
| `linked` | Everyone who linked a Guts&Bolts account (account verified) |
| `verified` | People with the Guts&Bolts Verified badge |
| `staff` | Guts&Bolts staff |
| `bwc` | Boltworks Club members |
| `tbc` | Turbo Boltworks Club members |
| `obc` | Overclocked Boltworks Club members |

People get only the club tier they have now. Banned accounts get none. Changes (a new tier, a
membership ending, an unlink, a ban) reach Discord within about 5 minutes.

## Turning it on (once)

In the [Discord Developer Portal](https://discord.com/developers/applications), open the bot's application:

1. **General Information**: copy the *Application ID* (`DISCORD_CLIENT_ID`) and the *Public Key* (`DISCORD_PUBLIC_KEY`).
2. **OAuth2**: copy the *Client Secret* (`DISCORD_CLIENT_SECRET`). Under *Redirects* add
   `https://gutsandbolts.net/api/discord/callback`.
3. **Bot**: the token is already saved as `DISCORD_BOT_TOKEN`. No privileged intents are needed.

In Discord itself:

4. Make the roles (for example "Linked account", "Boltworks Club", "Turbo Boltworks Club",
   "Overclocked Boltworks Club"). Turn on Developer Mode (User Settings > Advanced), then right-click
   each role and *Copy Role ID*. Right-click the server icon and *Copy Server ID* (`DISCORD_GUILD_ID`).
5. Give the bot's role *Manage Roles*, and drag it **above** the roles it gives (Discord's rule).
6. Invite the bot with the `applications.commands` scope too, so `/verify` shows up.

In Cloudflare (Workers & Pages > project-guts-and-bolts > Settings > Variables and Secrets):

7. Add `DISCORD_CLIENT_ID`, `DISCORD_PUBLIC_KEY`, `DISCORD_GUILD_ID` as text, `DISCORD_CLIENT_SECRET` as a Secret, and
   `DISCORD_ROLES` like `linked=111,bwc=222,tbc=333,obc=444` (role IDs from step 4; leave out any kind you don't want).

8. Last, back in the Developer Portal's **General Information**, set *Interactions Endpoint URL* to
   `https://gutsandbolts.net/api/discord/interactions`. Discord tests the address when you save, so it
   only works once `DISCORD_PUBLIC_KEY` is in Cloudflare (step 7).

Within 5 minutes the bot adds `/verify` to the server, and the Discord box shows up in the website's Settings.

## Always online (optional)

Discord only shows a bot as online while it keeps a live connection open. The bot works without it;
it only changes how it looks. To turn it on, add the setting `DISCORD_ALWAYS_ONLINE` = `on`.
Remove it and the bot goes offline within a minute.

It keeps one Durable Object awake all the time: about 330,000 GB-seconds a month. On the Workers Paid
plan 400,000 a month are included, shared with the game server, and more costs $12.50 per million.
On the free plan the daily allowance (13,000 GB-seconds) would be almost used up by this alone, so
don't turn it on there.
