# Notes de développement — STM32F7308-DK-micro_v2

Carte : **32F7308DISCOVERY** (STM32F730I8K6, 216 MHz, 64 Ko de flash interne, 256 Ko de RAM)
Outils : STM32CubeIDE 2.1.1, GCC 14.3, firmware STM32Cube F7 V1.17.4 (pour les drivers BSP)

**v2** : l'application s'exécute entièrement depuis la flash QSPI externe, lancée par un petit bootloader en flash interne (voir §5). Les sections 1 à 4 décrivent l'application, inchangée sur le fond par rapport à la v1.

## 1. Ce que fait le programme

- Affiche **« Hello World! »** sur l'écran 240×240 (contrôleur ST7789H2, piloté par le FMC).
- Lit les **4 canaux micro** (2 paires de micros MEMS numériques DMIC1 et DMIC2) à travers le codec **WM8994** et le **SAI2** en TDM 4 slots, à **16 kHz**, avec un DMA circulaire.
- Affiche **4 vu-mètres** (M1 à M4) avec la valeur crête de chaque micro.

## 2. Organisation du code

| Fichier | Rôle |
|---|---|
| `Core/Src/main.c` | Application (tout est dans les blocs `USER CODE`) |
| `Core/Src/stm32f7xx_it.c` | Handlers `DMA2_Stream6_IRQHandler`, `EXTI15_10_IRQHandler`, diagnostic du MemManage |
| `Core/Inc/main.h` | Macro `QSPI_DATA` (désormais facultative) |
| `STM32F730I8KX_FLASH.ld` | Tout en QSPI (vecteurs, code, constantes), données en RAM |
| `ExtMem_Boot/` | Projet du bootloader : `Core/Src/main.c` + copie des drivers HAL/BSP nécessaires |
| `scripts/` | `flash_boot.bat`, `flash_app.bat` |
| `Drivers/BSP/STM32F7308-Discovery/` | Drivers ST de la carte : `discovery`, `lcd`, `audio`, `qspi` |
| `Drivers/BSP/Components/` | `st7789h2` (écran), `wm8994` (codec audio), `mx25l512` (flash QSPI), `Common` |
| `Utilities/Fonts/` | Polices du BSP, **incluses par `stm32f7308_discovery_lcd.c`**. Ne pas les ajouter à la compilation, sinon les symboles sont définis deux fois. |
| `backup_original/` | Fichiers d'origine avant toute modification |

Fonctions principales de `main.c` :
- `MPU_Config_FMC()` : ouvre les zones mémoire externes dans le MPU (voir §4).
- `App_LCD_Init()` : initialise l'écran et dessine le texte et les cadres.
- `App_Mic_Init()` : initialise le codec et le SAI, puis lance l'enregistrement DMA.
- `App_Mic_ProcessHalf()` : **c'est là qu'on ajoute son propre traitement audio** (appelée sous interruption tous les 256 échantillons, soit 16 ms).
- `App_LCD_DrawLevels()` : dessine les vu-mètres, depuis la boucle principale.

L'ordre d'initialisation compte. Dans `USER CODE 2`, on libère d'abord le SAI configuré par CubeMX, puis on initialise l'écran, et enfin les micros. La QSPI n'est plus initialisée par l'application : c'est le bootloader qui s'en charge.

## 3. Les micros

- Format du buffer `mic_buffer` : les trames sont entrelacées. L'échantillon `n` du micro `ch` est à `mic_buffer[n*4 + ch]`.
- Correspondance des slots selon le driver ST : slot 0 = DMIC1 gauche, slot 1 = DMIC2 gauche, slot 2 = DMIC1 droite, slot 3 = DMIC2 droite.
- Gain : `BSP_AUDIO_IN_SetVolume(85)`. L'échelle va de 0 (muet) à 80 (0 dB) puis à 100 (+17,6 dB).
- Le BSP **remplace** la config SAI2 de CubeMX : TDM 4 slots, maître en réception, horloge passée sur PLLI2S. C'est pour ça que `hsai_BlockA2` et `hsai_BlockB2` sont désinitialisés juste avant.
- Le BSP active l'interruption `EXTI15_10` (broche SAI2_INT, PG15) sans fournir de handler. Le projet en ajoute un minimal dans `stm32f7xx_it.c`, qui ne fait qu'acquitter les drapeaux. **Si un jour tu actives EXTI15_10 dans CubeMX, supprime ce handler**, sinon il sera défini deux fois.
- Les callbacks `BSP_AUDIO_IN_HalfTransfer_CallBack` et `BSP_AUDIO_IN_TransferComplete_CallBack` tournent sous interruption : il faut y rester bref.
- **D-cache** : il est activé en v2. Le buffer DMA est aujourd'hui en DTCM (0x20000920, zone jamais cachée), mais il pourrait passer en SRAM1 si on ajoute d'autres buffers. Les callbacks invalident donc le demi-buffer (`SCB_InvalidateDCache_by_Addr`) avant de le lire. Tout nouveau buffer DMA doit être aligné sur 32 octets, avec une taille multiple de 32, et être invalidé de la même façon.

## 4. MPU — piège n°1 (MemManage fault)

Le `MPU_Config()` généré par CubeMX crée une région 0 « no access » de 4 Go, avec un masque de sous-régions `0x87`. Il **interdit toute la plage 0x60000000‑0xDFFFFFFF**. `MPU_Config_FMC()`, appelée dans `USER CODE Init` donc avant `MX_FMC_Init()`, rouvre les zones nécessaires :

| Région | Adresse | Taille | Usage | Attributs |
|---|---|---|---|---|
| 1 | 0x60000000 | 512 Ko | PSRAM (FMC NE1) | Normale, non cacheable |
| 2 | 0x64000000 | 512 Ko | Écran LCD (FMC NE2) | Device |
| 3 | 0x90000000 | 64 Mo | Flash QSPI mappée en mémoire (code de l'application) | Lecture seule, **exécutable**, cacheable write-through |
| 4 | 0xA0000000 | 8 Ko | **Registres FMC (0xA0000000) + QUADSPI (0xA0001000)** | Device |

Le bootloader configure exactement les mêmes régions avant de sauter à l'application. C'est indispensable : le `MPU_Config()` de CubeMX réactive le MPU avec la région 0 « no access » **avant** l'appel de `MPU_Config_FMC()`. Pendant ce court intervalle, le code ne continue à s'exécuter en QSPI que grâce à la région 3 laissée par le bootloader.

C'est la région 4 qui manquait au départ : sans elle, le programme part en MemManage dès `MX_FMC_Init()`. Le projet CubeMX d'origine avait déjà ce problème.

Pour diagnostiquer un MemManage fault, `MemManage_Handler` copie deux registres dans des variables :
- `mmfsr` (octet MMFSR de `SCB->CFSR`) : si le bit 7 vaut 1, `mmfar` contient l'adresse fautive ; si le bit 0 vaut 1, c'est une tentative d'exécution de code dans une zone interdite.
- `mmfar` (`SCB->MMFAR`).

Ces deux variables se lisent dans la vue *Variables*. CubeIDE propose aussi *Window → Show View → Fault Analyzer*.

## 5. Exécution depuis la flash QSPI (XIP) — architecture v2

### Principe (ST AN5188, exemple `Templates/ExtMem_Boot`)
Le STM32F730 ne peut pas démarrer directement en QSPI : au reset, la QSPI n'est pas initialisée, et les adresses de boot (`BOOT_ADD0/1`) ne peuvent pas pointer vers 0x90000000. ST propose donc deux programmes :

1. **ExtMem_Boot**, dans la flash interne (0x08000000), environ 9 Ko. Il :
   - configure le MPU (mêmes régions que l'application, QSPI exécutable) ;
   - règle l'horloge à 216 MHz (copie exacte de `SystemClock_Config()` de l'application) ;
   - initialise la QSPI avec le BSP (`BSP_QSPI_Init()` puis `BSP_QSPI_EnableMemoryMappedMode()`, la séquence validée en v1) ;
   - fait jusqu'à **3 tentatives**, avec 2 ms d'attente avant chacune. Juste après un reset, la flash QSPI ne répond pas toujours correctement à la première séquence d'initialisation (voir « Piège du premier démarrage » ci-dessous) ;
   - vérifie la table des vecteurs à 0x90000000 : pile initiale en RAM, et `Reset_Handler` en QSPI avec le bit Thumb ;
   - arrête le SysTick, désactive et acquitte toutes les IT du NVIC, positionne `VTOR = 0x90000000`, charge la pile (MSP) puis saute au `Reset_Handler` de l'application.
2. **L'application**, liée à 0x90000000 (`STM32F730I8KX_FLASH.ld`) :
   - `.isr_vector`, `.text`, `.rodata` (polices comprises), `.ARM*`, `init/fini_array` → QSPI ;
   - `.data` → RAM, avec ses valeurs initiales en QSPI (copiées par le startup) ;
   - `.bss`, tas, pile → RAM.

   La mémoire FLASH interne n'apparaît plus dans le script de linker : rien de l'application ne peut écraser le bootloader.

Le projet du bootloader est autonome : il contient sa propre copie des fichiers HAL, CMSIS et BSP QSPI dont il a besoin. Il est placé dans `ExtMem_Boot/`, un dossier que le build de l'application ignore (ses *source entries* se limitent à `Core`, `Drivers`, `Middlewares` et `USB_HOST`).

### Piège du premier démarrage (corrigé)
Première version du bootloader : une seule initialisation de la QSPI, lancée environ 1 ms après le reset. Résultat : LED verte en clignotement lent (« pas d'application valide ») et écran éteint. Pourtant, la flash contenait bien l'application : le debugger, qui lit la flash par le loader externe, montrait une table des vecteurs correcte à 0x90000000. Le processeur, lui, lisait autre chose en mode memory-mapped.

Avec un délai et une nouvelle tentative, le démarrage fonctionne. La flash MX25L512 n'était donc pas encore prête au premier essai : après un reset ou une programmation, elle demande un temps de récupération. En v1, ce problème n'apparaissait pas, car `BSP_QSPI_Init()` n'était appelée qu'après toutes les initialisations CubeMX, plusieurs millisecondes plus tard.

En cas de blocage, la variable `boot_diag` du bootloader (vue *Expressions*, en déboguant le projet ExtMem_Boot) donne :
- les deux premiers mots lus en mode indirect et en mode memory-mapped ;
- le nombre de tentatives ;
- le code retour du BSP ;
- le registre `QUADSPI->SR`.

### Ce que l'application ne doit plus faire
- **Reconfigurer la QSPI** : ni `MX_QUADSPI_Init()`, ni `BSP_QSPI_Init()`, ni `HAL_QSPI_DeInit()`. Le processeur perdrait son code. Dans le `.ioc` (*Project Manager → Advanced Settings*), `MX_QUADSPI_Init` est réglé sur « Do Not Generate Function Call ». La fonction reste générée, et `(void)MX_QUADSPI_Init;` évite l'avertissement « defined but not used ».
- **Changer l'horloge système** : `HAL_RCC_OscConfig()` refuse de modifier une PLL déjà utilisée comme horloge système ; elle n'accepte que si la configuration demandée est identique. L'application rappelle `SystemClock_Config()`, donc celle du boot doit rester **strictement identique** : PLLM=25, PLLN=432, PLLP=2, PLLQ=9, 7 wait states. Toute modification de l'horloge dans CubeMX doit être reportée dans `ExtMem_Boot/Core/Src/main.c`. Sinon, l'application part dans `Error_Handler()` dès le démarrage. La QSPI tourne à HCLK/2 = 108 MHz.
- `PeriphCommonClock_Config()` (PLLSAI pour le SAI2 et l'USB) peut rester : la QSPI n'utilise pas la PLLSAI.

### Caches
`SCB_EnableICache()` et `SCB_EnableDCache()` sont appelés juste après `MPU_Config()`. Ces appels sont générés par CubeMX à partir des réglages `CORTEX_M7.CPU_ICache/CPU_DCache=Enabled` du `.ioc`. Sans I-cache, chaque instruction serait lue en QSPI et le programme serait plusieurs fois plus lent. Voir §3 pour la cohérence du D-cache avec le DMA.

### Programmer
- **Bootloader** (une seule fois) : `scripts\flash_boot.bat`, ou la config de debug `STM32F7308-DK-ExtMem_Boot`.
- **Application** : `scripts\flash_app.bat`, ou la config de debug `STM32F7308-DK-micro_v2`, qui est préréglée ainsi :
  - *Debugger → External loaders* : `MX25L512G_STM32F7308-DISCO.stldr`. Le chemin du fichier se trouve dans le `.launch` ; il faut l'adapter si la version de CubeIDE change ;
  - *Startup → Program Counter* : « Specified vector table » = `08000000` (sans `0x` : CubeIDE l'ajoute). Après un `load`, GDB place le PC sur le point d'entrée de l'ELF, c'est-à-dire le `Reset_Handler` en QSPI, alors que la QSPI n'est pas encore mappée. Avec ce réglage, CubeIDE lit le vecteur de reset du bootloader et démarre par lui. Le bootloader saute ensuite à l'application, qui s'arrête sur `main`.
  - Les points d'arrêt en QSPI sont des points d'arrêt matériels : le Cortex-M7 en propose 8 au maximum.

Si la config de debug ne parvient pas à programmer la QSPI, il reste la méthode éprouvée en v1 : `flash_app.bat`, puis une session de debug avec *Download* décoché dans *Startup → Load Image and Symbols*.

### Vérifications après compilation
Le fichier `.map` ou la console *Build Analyzer* doit montrer :
- `.isr_vector` à 0x90000000, et aucune section à 0x08000000 ;
- `.data` en RAM (VMA 0x20000000), avec sa LMA en QSPI ;
- `g_pfnVectors` = 0x90000000, et `mic_buffer` en 0x2000xxxx.

Résultat actuel (Debug, -Og) : environ 60 Ko en QSPI, 11 Ko de RAM ; bootloader : 8,9 Ko de flash interne.

## 6. Taille du code

- La contrainte des 64 Ko de flash interne (v1 : 81 % en -Og, et -O0 ne tenait pas) disparaît : l'application dispose de 64 Mo en QSPI.
- La config Debug reste en -Og. On peut la repasser en -O0 pour un debug plus confortable.
- La RAM (256 Ko) est désormais réservée aux données : DTCM (64 Ko, 0x20000000, sans cache, accessible par le DMA), puis SRAM1 et SRAM2.

## 7. Régénération avec CubeMX

- Le code applicatif est dans les blocs `USER CODE`, que CubeMX conserve.
- Le **`MPU_Config()` généré** garde la région 0 « no access ». Les régions ajoutées par `MPU_Config_FMC()` restent nécessaires, avec la région 3 exécutable.
- `MX_QUADSPI_Init()` n'est plus appelé (réglage du `.ioc`). `MX_SAI2_Init()` est toujours appelé, puis désinitialisé et remplacé par le BSP.
- Après une régénération, vérifier :
  - le script de linker : tout doit être en `QSPI`, rien en `FLASH` ;
  - l'absence de l'appel `MX_QUADSPI_Init();` dans `main()` ;
  - la présence de `SCB_EnableICache()` et `SCB_EnableDCache()` ;
  - les chemins d'include du `.cproject` : `../Drivers/BSP/STM32F7308-Discovery` et `../Drivers/BSP/Components/Common` ;
  - l'horloge, qui doit rester identique à celle du bootloader.

## 8. Diagnostic par les LED

| Symptôme | Programme | Cause |
|---|---|---|
| LD2 clignote très vite (50 ms) | boot | La flash QSPI ne répond pas (`BSP_QSPI_Init` ou passage en mode mappé échoué) |
| LD2 clignote lentement (500 ms) | boot | Pas d'application valide à 0x90000000 (QSPI vierge, ou ancien contenu de données v1) → `flash_app.bat` |
| LD1 + LD2 allumées fixes | boot | Échec de la configuration de l'horloge |
| Bloqué dans `Error_Handler` au démarrage | appli | Horloge différente de celle du bootloader (§5) |
| LD1 clignote vite (100 ms) | appli | Écran non détecté (`BSP_LCD_Init` a échoué) |
| Texte rouge « Erreur init audio » | appli | Le codec WM8994 ne répond pas |
| Bloqué dans `MemManage_Handler` | appli | Accès refusé par le MPU (voir §4, lire `mmfsr` et `mmfar`) ; `mmfsr` bit 0 = exécution interdite, par exemple si la région 3 n'est plus exécutable |
