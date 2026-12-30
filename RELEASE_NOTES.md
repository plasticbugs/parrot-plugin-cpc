Please update from 0.1.0. It could damage a file on your card.

- In 0.1.0, if a game saved to its disk, you chose START AGAIN in the menu, and the game saved again, that save could go into the last ROM file the plugin had read, usually `amsdos.rom` in `/BIOS`. It goes in the game's save file now.
- If you've used START AGAIN with a game that saves, copy your ROM files to `/BIOS` again.

Nothing else has changed.

Source: https://github.com/plasticbugs/parrot-plugin-cpc/tree/v0.1.1
