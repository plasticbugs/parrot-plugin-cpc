The first version. It plays Amstrad CPC 464 and 6128 games from disk images.

- It needs the CPC's ROMs in `/BIOS`: `cpc6128.rom` and `amsdos.rom`, and `cpc464.rom` if you want the 464. They don't come with it.
- Put your games in `/Amstrad CPC` on the card, as `.dsk`, `.sna` or `.zip` files, and press A on one to play it. Most disks start by themselves. For the others, pick the file from the list once, and the plugin remembers it.
- Press # for the menu: the CPC's keys, changing disks, a close-up for small text, and the sound.
- What a game writes to its disk goes in a file next to it. Your disk images are never changed.
- Games run at full speed, and most show about 45 to 50 pictures a second.
- USB game pads and keyboards work, through a powered hub.

What doesn't work: tapes (`.cdt`), the CPC Plus and cartridges, and a few games with unusual copy protection.

The plugin has no games or ROMs in it. MIT, with parts under LGPL 2.1 and BSD 3-Clause. THIRD-PARTY.md has the list.

Source: https://github.com/plasticbugs/parrot-plugin-cpc/tree/v0.1.0
