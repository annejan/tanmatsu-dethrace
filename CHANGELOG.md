# Changelog

## 0.3.3

- With a Google Stadia controller each trigger accelerated and braked at once.
  Now the right one accelerates and the left one brakes. Other controllers work
  as before.
- Built with tanmatsu-port-kit 0.4.3, which has the repair. Still ESP-IDF
  v6.0.2. In the game itself nothing changed: its files, settings and saved
  games stay as they are.

## 0.3.2

- The game starts at the volume that is set in the launcher, for the speaker
  or for headphones. Older versions always started at 100, the loudest. The
  volume keys change it until you leave the game, as before: it is not saved.
- The CD music plays in the menus. In 0.3.1 it stayed silent there, or came in
  short pieces, because the game left no time to decode it.
- When the game stands still for 30 seconds, the badge goes back to the
  launcher. In the released versions this was switched off by a setting.
- After a crash or a standstill there is a report in `/dethrace/crash.txt`.
- Writing to the SD card could fail when the badge's fast memory was full, in
  older versions too. The buffers for it are now in the large memory.
- Saved games and settings are read as they are.
- Built with tanmatsu-port-kit 0.4.2. Still ESP-IDF v6.0.2.

## 0.3.1

- USB gamepad: when another USB device beside the gamepad, such as a mouse,
  was unplugged, the gamepad did nothing any more. Fixed. Tested on a PC with
  raw USB reports through the badge's own USB code. On the badge this build
  only had a start check, to the main menu; nobody has tried the controller by
  hand.

## 0.3.0 and older

See the [releases](https://github.com/annejan/tanmatsu-dethrace/releases).
