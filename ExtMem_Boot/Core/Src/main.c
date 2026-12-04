/**
  ******************************************************************************
  * @file    main.c
  * @brief   Bootloader ExtMem_Boot pour la carte 32F7308DISCOVERY (STM32F730I8K6).
  *
  *          Le STM32F730 n'a que 64 Ko de flash interne. Comme dans les exemples
  *          ST (Templates/ExtMem_Boot, note AN5188), ce petit programme est
  *          place dans la flash interne (0x08000000) et :
  *            1. configure le MPU, l'horloge (216 MHz) et la QSPI ;
  *            2. passe la flash QSPI MX25L512 en mode memory-mapped (0x90000000) ;
  *            3. verifie qu'une application est presente en QSPI ;
  *            4. saute a cette application, qui s'execute directement depuis
  *               la QSPI (XIP : eXecute In Place).
  *
  *          IMPORTANT : l'application ne doit plus toucher a ce qui est configure
  *          ici (QSPI, horloge systeme). Elle peut appeler SystemClock_Config()
  *          uniquement si celle-ci est STRICTEMENT identique a celle du boot
  *          (HAL_RCC_OscConfig refuse de modifier une PLL utilisee comme horloge
  *          systeme).
  *
  *          Diagnostic par LED :
  *            - LD2 clignote tres vite (50 ms)  : la flash QSPI ne repond pas
  *            - LD2 clignote lentement (500 ms) : pas d'application valide en QSPI
  *                                               (QSPI vierge ou non programmee)
  ******************************************************************************
  */
#include "main.h"
#include "stm32f7308_discovery_qspi.h"

/* Private function prototypes -----------------------------------------------*/
static void MPU_Config(void);
static void SystemClock_Config(void);
static void LED_Init(void);
static void LED_BlinkForever(GPIO_TypeDef *port, uint16_t pin, uint32_t period_ms);
static uint32_t App_IsValid(void);
static void App_Jump(void) __attribute__((noreturn));

/* Diagnostic, lisible dans le debugger (vue Expressions : boot_diag) quand le
   boot reste bloque :
     sp_indirect / reset_indirect : 2 premiers mots de la QSPI lus en mode
                                    indirect (commande READ explicite)
     sp_mapped   / reset_mapped   : les memes mots lus en mode memory-mapped
     attempts                     : nombre de tentatives d'initialisation
     qspi_status                  : dernier code retour BSP_QSPI_xxx (0 = OK)
     qspi_sr                      : registre QUADSPI->SR a la fin */
typedef struct
{
  uint32_t sp_indirect;
  uint32_t reset_indirect;
  uint32_t sp_mapped;
  uint32_t reset_mapped;
  uint32_t attempts;
  uint32_t qspi_status;
  uint32_t qspi_sr;
} BootDiag_t;

volatile BootDiag_t boot_diag;

#define BOOT_QSPI_ATTEMPTS  3U

/**
  * @brief  Point d'entree du bootloader.
  */
int main(void)
{
  MPU_Config();

  /* SysTick 1 ms : utilise par les timeouts du driver QSPI */
  HAL_Init();

  SystemClock_Config();

  LED_Init();

  /* QSPI : mode QPI, adresses sur 4 octets, puis projection a 0x90000000.
     Meme sequence que celle validee dans le projet v1 (BSP ST).
     Plusieurs tentatives : la flash peut sortir d'un reset ou d'une
     programmation et ne pas repondre correctement du premier coup. */
  uint32_t valid = 0U;
  for (uint32_t attempt = 1U; (attempt <= BOOT_QSPI_ATTEMPTS) && !valid; attempt++)
  {
    uint32_t vec[2] = {0U, 0U};
    uint8_t  status;

    boot_diag.attempts = attempt;
    HAL_Delay(2U);

    status = BSP_QSPI_Init();
    if (status == QSPI_OK)
    {
      /* Lecture en mode indirect, pour comparer avec le mode memory-mapped */
      status = BSP_QSPI_Read((uint8_t *)vec, 0U, sizeof(vec));
      boot_diag.sp_indirect    = vec[0];
      boot_diag.reset_indirect = vec[1];
    }
    if (status == QSPI_OK)
    {
      status = BSP_QSPI_EnableMemoryMappedMode();
    }
    boot_diag.qspi_status = status;
    boot_diag.qspi_sr     = QUADSPI->SR;

    if (status == QSPI_OK)
    {
      const volatile uint32_t *mapped = (const volatile uint32_t *)APPLICATION_ADDRESS;
      boot_diag.sp_mapped    = mapped[0];
      boot_diag.reset_mapped = mapped[1];
      valid = App_IsValid();
    }
  }

  if (boot_diag.qspi_status != QSPI_OK)
  {
    LED_BlinkForever(LD2_GPIO_Port, LD2_Pin, 50U);
  }
  if (!valid)
  {
    LED_BlinkForever(LD2_GPIO_Port, LD2_Pin, 500U);
  }

  App_Jump();
}

/**
  * @brief  Verifie la table des vecteurs de l'application en QSPI :
  *         - mot 0 (pile initiale) dans la RAM interne ;
  *         - mot 1 (Reset_Handler) dans la QSPI, en mode Thumb (bit 0 a 1).
  *         Une flash vierge (0xFFFFFFFF) ou un autre contenu est rejete.
  */
static uint32_t App_IsValid(void)
{
  const volatile uint32_t *vectors = (const volatile uint32_t *)APPLICATION_ADDRESS;
  uint32_t sp    = vectors[0];
  uint32_t reset = vectors[1];

  if ((sp < RAM_START) || (sp > RAM_END))
  {
    return 0U;
  }
  if ((reset < APPLICATION_ADDRESS) ||
      (reset >= (APPLICATION_ADDRESS + APPLICATION_MAX_SIZE)) ||
      ((reset & 1U) == 0U))
  {
    return 0U;
  }
  return 1U;
}

/**
  * @brief  Remet le coeur dans un etat "propre" puis saute a l'application.
  *         L'horloge, la QSPI et le MPU restent configures.
  */
static void App_Jump(void)
{
  const volatile uint32_t *vectors = (const volatile uint32_t *)APPLICATION_ADDRESS;
  uint32_t sp    = vectors[0];
  uint32_t reset = vectors[1];

  __disable_irq();

  /* Arret du SysTick du boot (l'application utilise TIM1 comme base de temps) */
  SysTick->CTRL = 0U;
  SysTick->LOAD = 0U;
  SysTick->VAL  = 0U;
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;

  /* Desactive et acquitte toutes les interruptions (dont QUADSPI_IRQn, activee
     par le BSP) : l'application repart d'un NVIC vierge. */
  for (uint32_t i = 0U; i < (sizeof(NVIC->ICER) / sizeof(NVIC->ICER[0])); i++)
  {
    NVIC->ICER[i] = 0xFFFFFFFFU;
    NVIC->ICPR[i] = 0xFFFFFFFFU;
  }

  /* Table des vecteurs de l'application (elle la repositionne aussi elle-meme) */
  SCB->VTOR = APPLICATION_ADDRESS;
  __DSB();
  __ISB();

  /* PRIMASK a 0 comme apres un reset : l'application ne fait pas __enable_irq() */
  __enable_irq();

  /* Charge la pile de l'application et saute a son Reset_Handler.
     En assembleur : apres le changement de MSP, plus aucune variable locale
     ne doit etre lue sur la pile. */
  __asm volatile (
    "msr msp, %0 \n"
    "bx  %1      \n"
    :
    : "r" (sp), "r" (reset)
    : "memory");

  while (1)
  {
  }
}

/**
  * @brief  Horloge systeme : 216 MHz depuis le HSE 25 MHz.
  *         COPIE EXACTE de SystemClock_Config() de l'application (generee par
  *         CubeMX) : l'application la rappelle, et HAL_RCC_OscConfig() renvoie
  *         une erreur si la PLL systeme est deja active avec d'autres reglages.
  *         Si l'horloge change dans CubeMX, il faut reporter le changement ici.
  */
static void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  HAL_PWR_EnableBkUpAccess();

  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 25;
  RCC_OscInitStruct.PLL.PLLN = 432;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  if (HAL_PWREx_EnableOverDrive() != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_7) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief  MPU : meme decoupage que l'application (voir MPU_Config_FMC() dans
  *         son main.c). Les regions restent actives apres le saut, en
  *         particulier la region 3 qui autorise l'execution en QSPI : sans elle,
  *         la region 0 "no access" de l'application bloquerait le code.
  *         - Region 0 : 4 Go "no access" sauf sous-regions 0x00000000-0x5FFFFFFF
  *                      et 0xE0000000-0xFFFFFFFF (protection contre les acces
  *                      speculatifs, identique au MPU_Config() de CubeMX)
  *         - Region 1 : PSRAM 0x60000000, 512 Ko, normale non cacheable
  *         - Region 2 : ecran 0x64000000, 512 Ko, Device
  *         - Region 3 : QSPI 0x90000000, 64 Mo, lecture seule, EXECUTABLE,
  *                      cacheable write-through
  *         - Region 4 : registres FMC + QUADSPI 0xA0000000, 8 Ko, Device
  */
static void MPU_Config(void)
{
  MPU_Region_InitTypeDef MPU_InitStruct = {0};

  HAL_MPU_Disable();

  MPU_InitStruct.Enable           = MPU_REGION_ENABLE;
  MPU_InitStruct.Number           = MPU_REGION_NUMBER0;
  MPU_InitStruct.BaseAddress      = 0x0;
  MPU_InitStruct.Size             = MPU_REGION_SIZE_4GB;
  MPU_InitStruct.SubRegionDisable = 0x87;
  MPU_InitStruct.TypeExtField     = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_NO_ACCESS;
  MPU_InitStruct.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable      = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
  HAL_MPU_ConfigRegion(&MPU_InitStruct);

  /* PSRAM */
  MPU_InitStruct.Number           = MPU_REGION_NUMBER1;
  MPU_InitStruct.BaseAddress      = 0x60000000;
  MPU_InitStruct.Size             = MPU_REGION_SIZE_512KB;
  MPU_InitStruct.SubRegionDisable = 0x00;
  MPU_InitStruct.TypeExtField     = MPU_TEX_LEVEL1;
  MPU_InitStruct.AccessPermission = MPU_REGION_FULL_ACCESS;
  MPU_InitStruct.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable      = MPU_ACCESS_NOT_SHAREABLE;
  MPU_InitStruct.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
  HAL_MPU_ConfigRegion(&MPU_InitStruct);

  /* Ecran LCD */
  MPU_InitStruct.Number           = MPU_REGION_NUMBER2;
  MPU_InitStruct.BaseAddress      = 0x64000000;
  MPU_InitStruct.Size             = MPU_REGION_SIZE_512KB;
  MPU_InitStruct.TypeExtField     = MPU_TEX_LEVEL0;
  MPU_InitStruct.IsShareable      = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable     = MPU_ACCESS_BUFFERABLE;
  HAL_MPU_ConfigRegion(&MPU_InitStruct);

  /* Flash QSPI : code et constantes de l'application (XIP) */
  MPU_InitStruct.Number           = MPU_REGION_NUMBER3;
  MPU_InitStruct.BaseAddress      = 0x90000000;
  MPU_InitStruct.Size             = MPU_REGION_SIZE_64MB;
  MPU_InitStruct.TypeExtField     = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_PRIV_RO_URO;
  MPU_InitStruct.DisableExec      = MPU_INSTRUCTION_ACCESS_ENABLE;
  MPU_InitStruct.IsShareable      = MPU_ACCESS_NOT_SHAREABLE;
  MPU_InitStruct.IsCacheable      = MPU_ACCESS_CACHEABLE;
  MPU_InitStruct.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
  HAL_MPU_ConfigRegion(&MPU_InitStruct);

  /* Registres FMC + QUADSPI */
  MPU_InitStruct.Number           = MPU_REGION_NUMBER4;
  MPU_InitStruct.BaseAddress      = 0xA0000000;
  MPU_InitStruct.Size             = MPU_REGION_SIZE_8KB;
  MPU_InitStruct.TypeExtField     = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_FULL_ACCESS;
  MPU_InitStruct.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable      = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable     = MPU_ACCESS_BUFFERABLE;
  HAL_MPU_ConfigRegion(&MPU_InitStruct);

  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

/**
  * @brief  LD1 et LD2 en sortie, eteintes.
  */
static void LED_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  HAL_GPIO_WritePin(LD1_GPIO_Port, LD1_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_RESET);

  GPIO_InitStruct.Mode  = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull  = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Pin   = LD1_Pin;
  HAL_GPIO_Init(LD1_GPIO_Port, &GPIO_InitStruct);
  GPIO_InitStruct.Pin   = LD2_Pin;
  HAL_GPIO_Init(LD2_GPIO_Port, &GPIO_InitStruct);
}

static void LED_BlinkForever(GPIO_TypeDef *port, uint16_t pin, uint32_t period_ms)
{
  while (1)
  {
    HAL_GPIO_TogglePin(port, pin);
    HAL_Delay(period_ms);
  }
}

/**
  * @brief  Erreur d'initialisation de l'horloge : LD1 et LD2 allumees.
  */
void Error_Handler(void)
{
  __disable_irq();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  LED_Init();
  HAL_GPIO_WritePin(LD1_GPIO_Port, LD1_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_SET);
  while (1)
  {
  }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  (void)file;
  (void)line;
}
#endif
