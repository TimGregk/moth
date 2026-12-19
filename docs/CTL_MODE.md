# Mode contrôleur USB (Moth + CityLoops)

Ajout à Moth v0.5.5 : le Play peut devenir, sans reflasher, un contrôleur
USB-MIDI dont les LED des pads et l'écran sont pilotés par l'hôte (CityLoops).

## Entrer dans le mode
- **Depuis le Play** : SETTINGS > page MIDI, 3e dial « CTRL USB » (appui encodeur).
- **Depuis CityLoops** : panneau POLYEND PLAY > bouton « Mode contrôleur (Moth) »
  (envoie SysEx `F0 7D 21 F7`).
- **Au démarrage** : SETTINGS > page MIDI, 4e dial « CTL BOOT » (appui encodeur
  = ON/OFF). Crée / supprime le fichier `CTLBOOT.FLG` à la racine de la carte SD.

## Sortir du mode
- Appui long **3 s sur l'encodeur** du Play, ou
- CityLoops : bouton « Retour Moth » (SysEx `F0 7D 20 F7`).
Moth n'a jamais été touché pendant le mode : son état (projet, réglages) est
intact, l'écran et les LED sont redessinés.

## Dans le mode
- Le séquenceur est arrêté à l'entrée ; le moteur audio tourne en tâche de fond
  mais ne joue rien. Aucun écran ni LED de Moth.
- Protocole identique au firmware autonome play_ctl (voir ctl_core.h,
  ctl_screen.h) : pads -> notes ch1/ch2, 12 boutons -> ch3 notes 0..11,
  potards -> CC 16..30 relatifs, encodeur -> CC 15 ; LED : notes, SysEx 01-05 ;
  écran : SysEx 10-14.

## Fichiers
Nouveaux : `apps/composer/core/ctl_mode.[ch]`, `ctl_core.[ch]`, `ctl_screen.[ch]`.
Modifiés : `apps/composer/Makefile`, `core/main.c`, `core/app_input.c`,
`pages/ui_settings.h`, `pages/ui_settings_pages.c`, `tests/test_settings_pages.c`.

## Écran v2 : vue CELLS (bandeau, cellules colorées, pied d'écran)

Ajout de commandes SysEx (`F0 7D <cmd> ... F7`, données 7 bits, texte ASCII) :

| cmd | données | rôle |
|---|---|---|
| 10 | `2` | vue CELLS (0 PARAMS, 1 BROWSER, 2 CELLS) |
| 15 | `crumb 00 main 00 right` | bandeau : fil d'Ariane (24 car.), texte principal (12), texte droit (12) |
| 16 | `gauche 00 milieu 00 droite` | pied d'écran, 12 caractères chacun |
| 17 | `lignes colonnes` | taille de la grille, 1..8 × 1..16 ; les cellules se répartissent sous le bandeau |
| 18 | `ligne col couleur flags label 00 sub` | une cellule ; couleur 0..15 = couleurs de piste du thème (0 = aucune) ; flags : 1 pleine, 2 sélectionnée (cadre blanc), 4 « now » (cadre rouge) ; label 6 car., sub 4 car. |
| 14 | – | efface aussi les cellules, le bandeau et le pied |

Sert à la matrice des modes (5 × 5), à ZOOM, BUILDS, LOOPS, etc. Les cellules sans couleur ni texte s'affichent comme un point.

### Écran v2 : en-têtes de rangée (cmd 0x19)
`F0 7D 19 row colour flags vol name 00 F7` — row 0..7, colour 0..15 (palette du thème), flags bit0 mute / bit1 sélectionnée / bit2 solo, vol 0..127, name ≤ 5 caractères.
Dès qu'une rangée est reçue, la vue CELLS passe en disposition « liste » : nom de piste, pas en petits blocs (cellules FILL = allumé, NOW = tête de lecture), M/S et barre de volume. La commande 14 (clear) revient à la grille simple.

## Screen backlight (v7)
`F0 7D 06 pct F7` sets the screen backlight (10..100 %) while in controller mode (applied through `ui_backend_hal_set_brightness`; not saved).

## v10 — SCOPE view (SysEx mode 3)

Fourth screen view used by the host for the granular SCAN window.
`10 03` selects it. `1A chunk v0..v31` sends the waveform peaks (10 chunks x 32 = 320 columns, one pixel each, chunk index 0..9, values 0..127),
`1B a_lo a_hi b_lo b_hi p_lo p_hi flags info1 00 info2` sends the window start/end and the scan position
(14-bit, LSB first, full width = 16383; flags bit0 shows the position marker) plus two info lines, and
`1C g0..gN` (N <= 12) the positions (0..127) of the grains alive. S-4 style (v13): the waveform is light grey inside the scan window and dark outside it; the window edges, the scan
position and the grains are hairlines (sub-pixel `gfx_strip`, because an EVE rect is inflated by the line width and cannot be thin).
The window edges have a short foot top and bottom, the grains are short ticks on the centre line.

## Firmware revision on screen (v12)
Every controller view shows the firmware revision (`CTL_FW_VERSION` in `ctl_mode.h`, e.g. `FW v12`) in grey at the top right of the header, so you can tell which build is flashed. It is bumped with every patch (v11 = SCAN SysEx routing fix, v12 = this header, v13 = S-4 style SCAN, v14 = knob tip + touch debounce).

## Knob tip and touch debounce (v14)
- `F0 7D 1D name 00 value F7` (ASCII, <= 24 chars each): on the SCOPE view the name and value of the knob being touched are drawn bottom-right, without leaving the view. An empty name hides the tip.
- Knob touch is debounced in the firmware: touched after 3 consecutive polls (75 ms), released after 2 (50 ms), which removes stray triggers.
