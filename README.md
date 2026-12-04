# STM32F7308-DK — Hello World + 4 micros MEMS (v2 : exécution depuis la QSPI)

Projet STM32CubeIDE pour la carte **32F7308DISCOVERY** (STM32F730I8K6). Il :

- affiche **« Hello World! »** sur l'écran LCD 240×240 ;
- acquiert en continu les **4 canaux micro** (2 paires de micros MEMS numériques) à travers le codec audio WM8994 ;
- affiche en temps réel **4 vu-mètres**, un par micro, avec leur valeur crête.

**Nouveauté de la v2** : tout le logiciel s'exécute directement depuis la **flash QSPI externe** (XIP, *eXecute In Place*). La RAM interne ne contient plus que les données (buffers d'acquisition, variables, pile). C'est l'architecture préconisée par ST pour le STM32F730, qui n'a que 64 Ko de flash interne (note d'application **AN5188**, exemple `Templates/ExtMem_Boot` du firmware STM32CubeF7).

## Matériel et logiciels

| | |
|---|---|
| Carte | STMicroelectronics 32F7308DISCOVERY (STM32F7308-DK) |
| MCU | STM32F730I8K6 — Cortex-M7 à 216 MHz, **64 Ko de flash interne**, 256 Ko de RAM |
| Écran | 1,54" 240×240, contrôleur ST7789H2, relié par le FMC |
| Audio | Codec WM8994 (I2C1 + SAI2), micros MEMS numériques DMIC1 et DMIC2 |
| Flash externe | Macronix MX25L512, 64 Mo, en Quad-SPI, mappée en mémoire à 0x90000000 |
| IDE | STM32CubeIDE 2.1.1 (GCC 14.3) |
| Drivers BSP | STM32Cube_FW_F7 V1.17.4 |

## Architecture mémoire

```
 Flash interne 0x08000000 (64 Ko)     Flash QSPI 0x90000000 (64 Mo)        RAM interne 0x20000000 (256 Ko)
 ┌──────────────────────────────┐     ┌──────────────────────────────┐     ┌──────────────────────────────┐
 │ ExtMem_Boot (~9 Ko)          │     │ Application                  │     │ .data / .bss                 │
 │  1. MPU, horloge 216 MHz     │     │  table des vecteurs          │     │  mic_buffer (DMA audio)      │
 │  2. QSPI en memory-mapped  ──┼──►  │  code (.text)                │     │  variables                   │
 │  3. vérifie l'application    │saut │  constantes, polices         │     │ tas + pile                   │
 │  4. saute à 0x90000000       │     │  valeurs init. de .data      │     │                              │
 └──────────────────────────────┘     └──────────────────────────────┘     └──────────────────────────────┘
```

Le dépôt contient donc **deux projets CubeIDE** :

| Projet | Dossier | Mémoire | Quand le programmer |
|---|---|---|---|
| `STM32F7308-DK-ExtMem_Boot` | `ExtMem_Boot/` | flash interne | une seule fois par carte |
| `STM32F7308-DK-micro_v2` | racine | flash QSPI | après chaque modification |

Les caches I et D du Cortex-M7 sont activés : ils compensent la lenteur relative de la QSPI.

## Fonctionnement

```
 DMIC1 (G/D) ─┐                       SAI2 bloc B (TDM 4 slots, 16 bits)
              ├─► WM8994 ──────────►  DMA2 Stream6 circulaire ──► mic_buffer[] (RAM)
 DMIC2 (G/D) ─┘   (I2C1)                                             │
                                          IT demi-buffer / buffer plein
                                                                     ▼
                                                       App_Mic_ProcessHalf()
                                                       (valeur crête par micro)
                                                                     │
                                                    boucle principale ▼
 Écran ST7789H2 ◄── FMC ◄── App_LCD_DrawLevels()
```

- Fréquence d'échantillonnage : **16 kHz** par micro, blocs de 256 échantillons (16 ms).
- Format du buffer : l'échantillon `n` du micro `ch` est à `mic_buffer[n*4 + ch]`.
- Pour ajouter ton propre traitement (filtrage, beamforming, détection…), c'est dans **`App_Mic_ProcessHalf()`** de `Core/Src/main.c`.

## Importer et compiler

1. Dans STM32CubeIDE : *File → Open Projects from File System…*, choisir le dossier du dépôt. CubeIDE détecte les **deux** projets (la racine et `ExtMem_Boot/`) : les importer tous les deux.
2. Compiler `STM32F7308-DK-ExtMem_Boot`, puis `STM32F7308-DK-micro_v2` (configuration **Debug**).

Le projet a été renommé `STM32F7308-DK-micro_v2` : il peut cohabiter avec la v1 dans le même workspace.

## Programmer la carte

### 1. Le bootloader (une seule fois)

Lancer `scripts\flash_boot.bat`, ou dans CubeIDE la configuration de debug `STM32F7308-DK-ExtMem_Boot`. Le bootloader remplace le programme de la v1 dans la flash interne.

### 2. L'application (à chaque modification)

**Depuis CubeIDE** : la configuration de debug `STM32F7308-DK-micro_v2.launch` est déjà réglée :
- *Debugger → External loaders* : `MX25L512G_STM32F7308-DISCO.stldr`, pour écrire dans la QSPI ;
- *Startup → Program Counter* : « Specified vector table » = `08000000` (sans `0x` : CubeIDE l'ajoute), pour qu'après le téléchargement le processeur démarre par le bootloader et non directement dans la QSPI, qui n'est pas encore mappée à ce moment-là.

**En ligne de commande** : lancer `scripts\flash_app.bat`, qui exécute la commande ci-dessous.

```bat
set CUBEPROG=C:\ST\STM32CubeIDE_2.1.1\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.win32_2.2.500.202603051304\tools\bin
"%CUBEPROG%\STM32_Programmer_CLI.exe" -c port=SWD mode=UR ^
  -el "%CUBEPROG%\ExternalLoader\MX25L512G_STM32F7308-DISCO.stldr" ^
  -d "Debug\STM32F7308-DK-micro_v2.elf" -v -rst
```

Adapte le chemin `CUBEPROG` à ta version de CubeIDE (variable d'environnement ou en tête des scripts).

## Organisation du dépôt

```
Core/                         Code applicatif (main.c, interruptions, config HAL)
Drivers/BSP/STM32F7308-Discovery/   Drivers ST de la carte : écran, audio, QSPI
Drivers/BSP/Components/       Composants : st7789h2, wm8994, mx25l512
Drivers/STM32F7xx_HAL_Driver/ HAL ST
Drivers/CMSIS/                CMSIS
Middlewares/, USB_HOST/       USB Host (généré par CubeMX)
Utilities/Fonts/              Polices du BSP (incluses par le driver LCD, à ne pas compiler à part)
STM32F730I8KX_FLASH.ld        Script de linker de l'application : tout en QSPI, données en RAM
STM32F7308-DK-micro_v2.ioc    Configuration STM32CubeMX
ExtMem_Boot/                  Projet du bootloader (flash interne), autonome
scripts/                      flash_boot.bat, flash_app.bat
backup_original/              Fichiers d'origine générés par CubeMX, avant modification
dev-note.md                   Notes de développement détaillées
```

Tout le code ajouté à l'application se trouve dans les blocs `/* USER CODE BEGIN … */` : il est conservé quand on régénère le projet avec CubeMX.

## Points d'attention

Le détail figure dans **[dev-note.md](dev-note.md)**. En résumé :

- **Ne jamais reconfigurer la QSPI dans l'application** (`MX_QUADSPI_Init`, `BSP_QSPI_Init`, `HAL_QSPI_DeInit`…) : le code s'exécute dedans. L'appel à `MX_QUADSPI_Init()` est désactivé dans le `.ioc`.
- **Horloge** : `SystemClock_Config()` du bootloader est une copie exacte de celle de l'application. Si tu changes l'horloge dans CubeMX, reporte la modification dans `ExtMem_Boot/Core/Src/main.c`, sinon l'application part dans `Error_Handler()`.
- **MPU** : la région 3 (QSPI) doit être exécutable, dans l'application comme dans le bootloader.
- **D-cache et DMA** : avant de lire un buffer rempli par DMA, il faut l'invalider (`SCB_InvalidateDCache_by_Addr`), comme dans les callbacks audio. Les buffers DMA doivent être alignés sur 32 octets.
- **Taille** : la limite des 64 Ko de flash interne disparaît. On peut repasser la config Debug en -O0 si on le souhaite.

## Diagnostic

| Symptôme | Cause probable |
|---|---|
| LD2 clignote très vite (50 ms) | Bootloader : la flash QSPI ne répond pas |
| LD2 clignote lentement (500 ms) | Bootloader : pas d'application valide en QSPI → `flash_app.bat` |
| LD1 et LD2 allumées fixes | Bootloader : échec de la configuration de l'horloge |
| LD1 clignote vite | Application : écran non détecté |
| « Erreur init audio » | Le codec WM8994 ne répond pas |
| Bloqué dans `Error_Handler` juste après le démarrage | Horloge de l'application différente de celle du bootloader |
| Bloqué dans `MemManage_Handler` | Accès refusé par le MPU : lire `mmfsr` et `mmfar` en debug |
| Rien ne se passe, l'ancien programme v1 tourne | Le bootloader n'a pas été programmé → `flash_boot.bat` |

## Licences

Les drivers et middlewares de STMicroelectronics (HAL, CMSIS, BSP, composants, USB Host, polices) sont soumis à leurs licences respectives. Les fichiers `LICENSE.txt` se trouvent dans les dossiers correspondants sous `Drivers/`, `ExtMem_Boot/Drivers/` et `Middlewares/`.
