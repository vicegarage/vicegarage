# ViceGarage

<p align="center"><img src="images/banner.jpg" width="800" alt="ViceGarage: 4 lots to buy, 172 spaces for your cars. Supercars in Pegassi Tower at dusk"></p>

A GTA VI **story mode** mod that adds four parking lots you can buy for your cars, inside the game's own garage
system. Part of the [ViceGarage suite](#part-of-the-vicegarage-suite) of plugins.

- **Buy them in the realty app** on your phone, like the game's own garages. Each one goes on sale as you get further in the story.
- They are real places you can visit, and your cars stand there. Both characters share them.
- Their spaces count when you register a car, just like any other garage.
- Cars you keep there are saved by the game and can be ordered from the game's own car delivery app.
- **Favorites:** mark the cars you drive most, and they come first in the delivery app, with a star.
- **Move your cars** between garages from your phone, back them up to a file and restore them.
- **Reserve a space** for one car: it stays that car's until you sell it.
- **Lost cars come back:** if a save lost cars or lots, the app offers to bring them back.

## The lots

| Lot | Where | Spaces | Price | On sale from |
|---|---|---|---|---|
| Taco Bomb Lot | Port Gellhorn | 9 | $7,500 | your 2nd home |
| Crescent Apartment Lot | Bayside | 11 | $85,000 | your 3rd home |
| The Y Parking Lot | Ocean Beach | 34 | $350,000 | your 4th home |
| Pegassi Tower | Tequesta Retreat | 118, over five floors | $1,000,000 | your 5th home |

A lot stays on sale, and stays yours, after the story moves you to another home. **Already have the Pegassi Tower garage from an
earlier version? You keep it**, and it shows as owned in the app.

<p align="center"><img src="images/lots.jpg" width="800" alt="The four lots with cars in them"></p>

## In the realty app

Pick a lot to set it as your destination or to see it on the map. On a lot you own there is also **Set Priority**: that lot gets
your cars first, and its picture has a star. Until you choose one yourself, the most expensive lot you own comes first.

<p align="center"><img src="images/realty-app.jpg" width="800" alt="The realty app: a lot on sale, the Buy button, the star and Set Priority"></p>

The lots are on the map too. Move the cursor over one to see its price, or the cars you keep there and how many spaces are empty.

<p align="center"><img src="images/map-card.jpg" width="800" alt="The map with the cursor on Taco Bomb Lot, on sale for $7,500, and on Pegassi Tower, with the cars kept there"></p>

<p align="center"><img src="images/lots-on-the-map.jpg" width="800" alt="The map with all four lots in the list"></p>

## Favorites in the delivery app

Open a stored car in the game's car delivery app and choose **Add to Favorites**. Your favorites come first among the stored
cars, each with a star, so the cars you drive most are at the top however many you own. **Remove from Favorites** takes the
star off again.

Favorites are kept in your save and in `ViceGarage-favorites.txt`, next to the mod. Keep that file if you play in Tequila's native mode:
there, it is the only place they are kept.

Without the delivery app's Premium, **Add to Favorites** stands in the place of Upgrade to Premium on a stored car's page while
you have a car out. The car you are using keeps the upgrade on its page.

<p align="center"><img src="images/favorites.jpg" width="800" alt="The car delivery app: Add to Favorites in a car's menu, and two favorite cars with a star at the top of the stored cars"></p>

## The ViceGarage app

Your phone has a **ViceGarage** app, shared by the mods of the suite, one tab each. It is drawn on the phone itself, like the
game's own apps. Tabs switch with the keys or buttons that change tabs in the game's own menus. The Garage tab has what you change while you play:

- Which way your cars are parked: nose out or nose in.
- Where the cars you put away go: your lots first, or the nearest garage with room, yours or the game's.

<p align="center"><img src="images/app.jpg" width="800" alt="The ViceGarage app on the phone: the Garage tab with its two switches, and the Cars tab with every garage"></p>

### Prices and free lots: ViceGarage.ini

What a lot costs, and which lots are yours without buying, is set in `ViceGarage.ini`, next to the mod. The mod writes the
file the first time it runs. Change it with the game closed.

```
; What each lot costs in the realty app, up to 10000000. 0: yours for free.
price home 2 = 7500
price home 3 = 85000
price home 4 = 350000
price home 5 = 1000000
; Lots that are yours without buying, in every save you play: none, all, or homes as in 2, 5.
get for free = none
```

Up to 0.4.5 these were in the app. The prices you had set there are kept. A lot you got for free in a save stays yours in
that save.

### The Cars tab: move cars, reserve a space, back them up, bring them back

- **Move a car** to any space in any garage you own, the lots as well as the game's own garages. Pick the garage, the car, and then
  where it goes. If another car is in that space, the two swap; the app asks first. Left and Right go eight spaces at a time.
- **Reserve a space:** pick a car that stands in one of your lots and choose **Reserve space**. No other car is put there, also while
  yours is out or in the impound lot. If you move the car, the reservation moves with it. It ends when you sell the car, or when you choose
  **Stop reserving space**. Only your lots can have reserved spaces, not the game's own garages.
- **Bring back lost cars:** the mod keeps lists of your cars and lots by itself. If the save you load has lost some, for example because the
  game saved without the mod, the tab says so and offers to bring them back. It asks first. **Forget them** is for cars you don't want back.
- **Back up cars** writes your cars to a file, with their paint, parts, plate and space. The file is `ViceGarage cars.txt`, in VISE's
  `plugins` folder. The backup before it is kept as `ViceGarage cars (before).txt`.
- **Restore cars** brings back the cars of that file that your save doesn't have. It is free, and it works in another save too. The
  others stay as they are. A car goes to its old space, or to a free one when that is taken.
- To restore, you need every garage the cars in the file were in. The app names the ones you don't have.

<p align="center"><img src="images/bring-back.jpg" width="800" alt="The Cars tab offers to bring back 10 cars and 1 lot, and has brought them back"></p>
<p align="center"><img src="images/reserve.jpg" width="800" alt="The Cars tab: a space reserved for a car"></p>

Boats, and a car that the story keeps in its place, can't be moved and aren't in the file. Neither is a name you gave a car.

<p align="center"><img src="images/cars-tab.jpg" width="800" alt="The Cars tab: the garages, the cars in Pegassi Tower by space, and where to move one"></p>

The app needs the menu kit that VISE's installer puts in its `scripts` folder (see below). Without it, the lots work as always and
the app tells you what is missing.

<p align="center"><img src="images/parking-direction.jpg" width="800" alt="The same car parked nose out and nose in"></p>

<p align="center"><img src="images/stored-vehicles.jpg" width="480" alt="The game's register screen: 3/121 stored vehicles"><br>The count when you register a car, with the 118 new spots in it.</p>

## The way into Pegassi Tower

Set a destination to it in the realty app. The way in is marked PARKING at the foot of the tower.

## Part of the ViceGarage suite

ViceGarage is one of a set of plugins that overhaul how the game keeps your cars and boats. Each one works on its own, and they
work together.

- ViceGarage (this one): four parking lots to buy for your cars, with 172 spaces in all.
- [ViceGaragePics](https://github.com/vicegarage/ViceGaragePics): a picture of each of your cars in the car delivery app.
- [ViceGarageBoats](https://github.com/vicegarage/ViceGarageBoats): five marinas for your boats, boat shops and boat delivery.

All three in one zip, always the newest versions: [ViceGarage-Suite.zip](https://github.com/vicegarage/vicegarage/releases/latest/download/ViceGarage-Suite.zip).

## Languages

English and Traditional Chinese, following the game's own language setting. The translation is by
[matt239768](https://github.com/matt239768). Want the mod in your language? Copy `lang/en.json`, translate the texts in it, and
[open an issue](https://github.com/vicegarage/vicegarage/issues/new/choose) with your file.

## Requires VISE

**This mod does not run without [VISE](https://github.com/letilav0/VISE), version 1.0.1 or later.** VISE is a separate, free
project that loads mods into the game. Download it from the [VISE releases page](https://github.com/letilav0/VISE/releases)
and install it first, **with its own installer**: the ViceGarage app uses the menu kit and the script runner it installs.

Versions of this mod up to 0.1.1 were made for ViceHook. From 0.2.0 on it is a VISE plugin and no longer works with ViceHook.

Offline story mode only. This repo contains no game files.

The lots you own, your cars and their spaces are all kept in the game's own save, so a backup of your saves is all you need. Prices,
the priority, the way cars are parked and where they go are the same for all your saves. They are in `ViceGarage.ini`, next to the mod.

## Before you install

> **Early work in progress. Back up your saves first.**

- **Started without the mod?** The save still loads, but the lots and the cars in them are missing. Put the mod back and load the save:
  if the game saved in the meantime, the lots come back by themselves and the Cars tab offers to bring back the cars. That works for saves made with 0.6.0 or later. Keep
  `ViceGarage cars (automatic).txt`, next to the mod: it has how your cars look.
- **Before you remove the mod for good,** move the cars you want to keep to the game's own garages with the app's Cars tab.
- **Back up your cars in the app now and then.** Should you lose any, put the mod back: the app offers to bring them back, or you
  restore them from the file. The mod writes that file only when you ask it to; the lists for lost cars it keeps by itself.
- The mod doesn't copy your saves any more, as it did up to 0.4.5. The copies it made are still there: folders named `saves-backup-` and
  a long number, next to the `saves` folder. Delete them if you don't need them.
- The game's own garages hold 20 cars at most. Pegassi Tower has 118 slots, which the mod adds to the game's data while it runs.
- The game itself only has room for 40 registered cars in total, counting both characters' cars and the ones in use. One more was
  never made. From 0.3.2 on, the mod raises that to 400 while it runs.
- The game's delivery app had room for only 32 entries in one of its lists, which crashed it with many cars. From 0.4.0 on, the
  mod raises that to 512 while it runs.
- Your lots fill before the game's own garages, even when one of those is closer, and the lot with the star comes first. If you'd
  rather have your cars go to the nearest garage with room, as in the game without the mod, choose that in the app. When you
  register a car, or order one that's kept somewhere else, the car you had goes to the first free space there. When you order
  a car that's kept in a lot, the one you had takes its space. The Cars tab shows where each car is parked.
- Drive a car out of a lot and it becomes your current car. The one you had before gets a space in that lot.
- Your cars are put out as you arrive at a lot from a distance, as in the game's own garages.
- The game only fills one garage at a time. When you are close to a lot and to the garage of one of your homes, the one nearest to you
  has its cars out. The Y Parking Lot is right beside your 4th home, so there the two swap as you walk from one to the other.
- The game's own random parked cars stay out of the spaces of a lot you own. Before you buy it, they park there as always.
- It works together with mods that add items to the game, such as Wardrobe Studio (from 0.2.2 on), and with Parq. If Parq is installed
  as a VISE package, in the `packages` folder, you need ViceGarage 0.4.1 or later.
- It only works with game build 1.0.2.1. On any other build it stays off.

## Install

1. **Required:** install [VISE](https://github.com/letilav0/VISE/releases) 1.0.1 or later, with its own installer. It goes in the folder of the program that runs
   the game, and makes a `plugins` folder there.
2. Download the zip from this repo's [Releases](https://github.com/vicegarage/vicegarage/releases) page and copy
   `ViceGarage.asi` into that `plugins` folder. You can also build it yourself (below).
3. If you had ViceGarage 0.1.1 in a ViceHook mods folder, delete that copy. Your garage and the cars in it carry over.
4. Start the game and load your story save. The lots are in the realty app on your phone once you have reached their home, and
   the settings are in the ViceGarage app.

If nothing happens, look for the lines that start with `ViceGarage:` in `vise.log`, next to `vise_core.dll`.

## Reporting a bug

Open an issue here: https://github.com/vicegarage/vicegarage/issues/new/choose

The form asks for a few things. The one that matters most is `vise.log` from your VISE folder: play until the problem shows, close the game, and attach the whole file. Without it most problems cannot be found.

Please also try once with only VISE and this mod installed. If the problem goes away, say which other mod brings it back.

## Build

You need Visual Studio 2022 or later (Desktop development with C++), CMake 3.21+ and git.

```
git clone https://github.com/vicegarage/vicegarage.git
cd vicegarage
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target ViceGarage
```

The result is `build\Release\ViceGarage.asi`. It needs nothing else at build time: VISE's plugin header is in `external/vise`.

## Credits

[VISE](https://github.com/letilav0/VISE) (MIT): its plugin header is in `external/vise`, with its licence.
Not affiliated with Rockstar Games or Take-Two Interactive.

## License

The code in this repo is under the [MIT License](LICENSE). VISE's plugin header in `external/vise` has its own licence.
The licence doesn't cover the game's own content in the pictures.
