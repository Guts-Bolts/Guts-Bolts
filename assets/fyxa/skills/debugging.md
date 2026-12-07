# Fixing errors and bugs in scripts and games

Use this when a script has an error, something is broken, or "it doesn't work".

1. Get the exact error first: get_errors {run: "latest"} lists script errors with their line numbers. get_output shows print() and warn() lines too.
2. Read the script that failed with read_script, at the line the error names. Check the object it talks about really exists (get_game_tree, get_object): many errors are "attempt to index nil", meaning a name or path is wrong or the object wasn't there yet (use :WaitForChild(name)).
3. Separate what you saw from what you guess. Don't call a likely cause confirmed.
4. Make one small fix with edit_script. Don't rewrite the whole script or delete the user's work.
5. Test again: playtest start, get_errors {run: "latest"}, playtest stop. "latest" only shows the newest playtest, so old fixed errors don't confuse you.
6. If it still fails, say what you tried and what is still unknown.

Common causes: a Script where a LocalScript was needed (or the other way round), code in the wrong place (ServerScriptService, StarterPlayerScripts, inside a ScreenGui), a Roblox API this engine doesn't have (search fyxa_knowledge_search before inventing one), and changing money or items from a LocalScript.
