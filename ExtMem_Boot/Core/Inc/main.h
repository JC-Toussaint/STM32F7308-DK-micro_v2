/**
  ******************************************************************************
  * @file    main.h
  * @brief   Bootloader ExtMem_Boot pour la carte 32F7308DISCOVERY.
  *
  *          Inspire de STM32Cube_FW_F7 / Projects/STM32F7308-DISCO/Templates/
  *          ExtMem_Boot (note d'application ST AN5188).
  ******************************************************************************
  */
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32f7xx_hal.h"

/* Adresse de l'application : debut de la flash QSPI projetee en memoire.
   Doit correspondre a l'ORIGIN de la memoire QSPI du linker de l'application. */
#define APPLICATION_ADDRESS   QSPI_BASE              /* 0x90000000 */
#define APPLICATION_MAX_SIZE  (64U * 1024U * 1024U)  /* MX25L512 : 64 Mo   */

/* Plage de RAM interne (DTCM + SRAM1 + SRAM2) : la pile initiale de
   l'application doit pointer dedans. */
#define RAM_START             0x20000000U
#define RAM_END               0x20040000U            /* 256 Ko */

/* LED utilisees pour le diagnostic (memes broches que dans l'application) */
#define LD1_Pin               GPIO_PIN_7
#define LD1_GPIO_Port         GPIOA
#define LD2_Pin               GPIO_PIN_1
#define LD2_GPIO_Port         GPIOB

void Error_Handler(void);

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
