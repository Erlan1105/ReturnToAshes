# Return to Ashes (version 0.1, NOT yet compiled or tested in game)

Drag a corpse into a campfire: it burns with FEC's effect and,
if it stays in the fire, turns into an ash pile (the loot stays in it).

## Requirements
SKSE64, Address Library, FEC (and its requirements). Skyrim 1.6.x, older than 1.7.

## Building on GitHub (nothing to install on your PC)
1. Create a repository on github.com.
2. "Add file > Upload files" and drag in the CONTENTS of this folder (including .github).
3. "Actions" tab > "build". If it did not start by itself, click "Run workflow".
4. When it finishes, download the "ReturnToAshes-mod" artifact and install the zip with Vortex.

If the build fails, copy the error lines and send them to Claude.

## Testing
1. In FEC's MCM, keep post-death effects on and set the fire chance to 100.
2. Kill a bandit without using fire and drag the body (hold E) into a campfire.
3. Wait: ~2s it burns, ~25s it turns to ash. Time does not count while a menu is open.

## Troubleshooting
Log: Documents\My Games\Skyrim Special Edition\SKSE\ReturnToAshes.log
- No "fire applied" line: the campfire was not recognized. Use bDebug=1.
- "fire applied" but no burning: check FEC's MCM.

## Limitations
Time spent in the fire resets when you load a save. Essential and summoned bodies are ignored.
