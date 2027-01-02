## Notes

Thanks to the contributors of [halo2-decompiled](https://github.com/kirklandsig/halo2-decompiled) for decompiling Halo 2's Xbox build, which makes a native build of Bungie's game possible. This port for the Allwinner H700 handhelds is [halo-2-anbernic-h700](https://github.com/kirklandsig/halo-2-anbernic-h700); its page has the measured frame rates and the known problems.

Copy your disc image of Halo 2 for the Xbox (an `.iso` file) into `ports/halo2`. It has to be the retail disc of 2004, unchanged; the PC version's files do not work. The first start copies the game's files out of it, which needs 4.5 GB of free space besides the image, and prepares the graphics. This takes about a quarter of an hour; the image can then be deleted. The log of each start is `ports/halo2/log.txt`, and the saves are in `ports/halo2/save`.

## Controls

| Button | Action |
|--|--|
| Left stick | Move |
| Right stick | Look |
| R2 | Fire |
| L2 | Throw a grenade, or fire the left weapon |
| Bottom face button | Jump, accept |
| Right face button | Melee, back |
| Left face button | Reload, action |
| Top face button | Change the weapon |
| L1 | Flashlight, or camouflage |
| R1 | Change the grenade |
| L3 | Crouch |
| R3 | Zoom |
| Start | Pause menu |
| Select + Start | Quit |

## Compile

See [the port's page](https://github.com/kirklandsig/halo-2-anbernic-h700#build-it-yourself).
