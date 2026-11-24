#include "stm32c5xx.h"
#include <stdint.h>

#ifndef RUN_FROM_RAM
#define RUN_FROM_RAM 0
#endif
#ifndef SWITCH_FROM_RAM
#define SWITCH_FROM_RAM 1
#endif
#ifndef CLOCK_SOURCE
#define CLOCK_SOURCE 1
#endif
#ifndef CLOCK_MHZ
#define CLOCK_MHZ 144
#endif
#ifndef FLASH_WS
#define FLASH_WS 4
#endif
#ifndef ICACHE_ENABLED
#define ICACHE_ENABLED 0
#endif
#ifndef PREFETCH_ENABLED
#define PREFETCH_ENABLED 0
#endif
#ifndef AHB_DIV2
#define AHB_DIV2 0
#endif
#ifndef VERIFY_COUNTERS
#define VERIFY_COUNTERS 0
#endif
#ifndef ENABLE_SYSTICK
#define ENABLE_SYSTICK 0
#endif

#define RAM_CODE __attribute__((section(".ramtext"), noinline))
#if RUN_FROM_RAM
#define LOOP_CODE RAM_CODE
#else
#define LOOP_CODE __attribute__((noinline))
#endif
#if SWITCH_FROM_RAM
#define CLOCK_CODE RAM_CODE
#else
#define CLOCK_CODE __attribute__((noinline))
#endif

/* 固定地址用于 SWD 取证；栈与测试代码均不占用该区。 */
volatile uint32_t diag[24] __attribute__((section(".diag")));
static uint32_t reference[16];
extern uint32_t __ram_start, __ram_end, __ram_load;
extern uint32_t __bss_start, __bss_end;
static uint32_t ram_vectors[128] __attribute__((aligned(512)));

void Reset_Handler(void);
void HardFault_Handler(void);
RAM_CODE void SysTick_Handler(void)
{
  ++diag[17];
}
void fault_capture(uint32_t *stack) RAM_CODE;
void fault_capture(uint32_t *stack)
{
  diag[6] = SCB->CFSR;
  diag[7] = SCB->HFSR;
  diag[8] = SCB->BFAR;
  diag[9] = stack[6];
  diag[10] = stack[5];
  diag[11] = stack[7];
  for (;;) { __NOP(); }
}

__attribute__((naked, section(".ramtext")))
void HardFault_Handler(void)
{
  __asm volatile("tst lr, #4\n"
                 "ite eq\n"
                 "mrseq r0, msp\n"
                 "mrsne r0, psp\n"
                 "b fault_capture\n");
}

__attribute__((section(".vectors"), used))
const uintptr_t vectors[128] = {
  [0] = 0x20010000U,
  [1] = (uintptr_t)Reset_Handler,
  [2] = (uintptr_t)HardFault_Handler,
  [3] = (uintptr_t)HardFault_Handler,
  [4] = (uintptr_t)HardFault_Handler,
  [5] = (uintptr_t)HardFault_Handler,
  [6] = (uintptr_t)HardFault_Handler,
  [15] = (uintptr_t)SysTick_Handler,
};

CLOCK_CODE static void set_clock(void)
{
  diag[1] = 1;
  RCC->CR1 |= RCC_CR1_HSISON;
  while (!(RCC->CR1 & RCC_CR1_HSISRDY)) {}

#if CLOCK_SOURCE == 1
  RCC->CR2 = (CLOCK_MHZ == 144 ? RCC_CR2_PSIFREQ_0 : 0U)
              | RCC_CR2_PSIREF_0 | RCC_CR2_PSIREFSRC_1;
  const uint32_t psi_start_cycles = DWT->CYCCNT;
  RCC->CR1 |= RCC_CR1_PSISON;
  while (!(RCC->CR1 & RCC_CR1_PSISRDY)) {}
  diag[18] = DWT->CYCCNT - psi_start_cycles;
#elif CLOCK_SOURCE == 2
  RCC->CR1 |= RCC_CR1_HSEON;
  while (!(RCC->CR1 & RCC_CR1_HSERDY)) {}
  RCC->CR2 = RCC_CR2_PSIFREQ_0 | RCC_CR2_PSIREF_0 | RCC_CR2_PSIREF_1;
  RCC->CR1 |= RCC_CR1_PSISON;
  while (!(RCC->CR1 & RCC_CR1_PSISRDY)) {}
#endif

  /* RM0522 Table 20：两项 Flash 时序参数必须在升频前写入并确认。 */
  const uint32_t acr = FLASH_WS | ((CLOCK_MHZ == 100 ? 1U : 2U) << 4)
                       | (PREFETCH_ENABLED ? FLASH_ACR_PRFTEN : 0U);
  FLASH->ACR = acr;
  while (FLASH->ACR != acr) {}
  diag[12] = FLASH->ACR;
  ICACHE->CR = ICACHE_CR_WAYSEL;
  while (ICACHE->SR & ICACHE_SR_BUSYF) {}
#if ICACHE_ENABLED
  ICACHE->CR |= ICACHE_CR_EN;
  while (ICACHE->SR & ICACHE_SR_BUSYF) {}
#endif
  RCC->CFGR2 = AHB_DIV2 ? RCC_CFGR2_HPRE_3 : 0U;
  __DSB();
  __ISB();
  diag[1] = 2;
  const uint32_t source = CLOCK_SOURCE == 0 ? 1U : 3U;
  RCC->CFGR1 = (RCC->CFGR1 & ~RCC_CFGR1_SW) | source;
  while (((RCC->CFGR1 & RCC_CFGR1_SWS) >> RCC_CFGR1_SWS_Pos) != source) {}
  __DSB();
  __ISB();
  /* 留出切换后的运行时间，再跳往待测 Flash 或 SRAM 循环。 */
  for (volatile uint32_t i = 0; i < 100000U; ++i) {}
  diag[13] = RCC->CFGR1;
  diag[1] = 3;
}

RAM_CODE static void verify_counters(void)
{
  const uint32_t expected = diag[4] * 16U;
  const uint32_t actual = diag[2];
  if (expected != actual)
  {
    ++diag[14];
    diag[15] = expected;
    diag[16] = actual;
  }
}

LOOP_CODE static void bench_loop(void)
{
  uint32_t seed = 0x12345678U;
  diag[1] = 4;
  for (;;)
  {
    seed = seed * 1664525U + 1013904223U;
    const uint32_t inverse = ~seed;
    if ((seed ^ inverse) != 0xffffffffU) { ++diag[5]; }
    for (uint32_t i = 0; i < 16U; ++i)
    {
      if (*(volatile uint32_t *)(0x08000000U + i * 0x800U) != reference[i])
      {
        ++diag[3];
      }
      ++diag[2];
    }
    ++diag[4];
#if VERIFY_COUNTERS
    verify_counters();
#else
    (void)verify_counters;
#endif
    if ((diag[4] & 0xffffU) == 0U) { GPIOC->ODR ^= 1U << 13; }
  }
}

void Reset_Handler(void)
{
  __disable_irq();
  DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  for (uint32_t *dst = &__ram_start, *src = &__ram_load; dst < &__ram_end;)
  {
    *dst++ = *src++;
  }
  for (uint32_t *p = &__bss_start; p < &__bss_end;) { *p++ = 0; }
  for (uint32_t i = 0; i < 24; ++i) { diag[i] = 0; }
  for (uint32_t i = 0; i < 128; ++i) { ram_vectors[i] = vectors[i]; }
  SCB->VTOR = (uint32_t)ram_vectors;
  __DSB();
  __ISB();
  diag[0] = 0xc5422026U;
  for (uint32_t i = 0; i < 16; ++i)
  {
    reference[i] = *(volatile uint32_t *)(0x08000000U + i * 0x800U);
  }
  RCC->AHB2ENR |= RCC_AHB2ENR_GPIOCEN;
  (void)RCC->AHB2ENR;
  GPIOC->MODER = (GPIOC->MODER & ~(3U << 26)) | (1U << 26);
  set_clock();
#if ENABLE_SYSTICK
  SysTick->LOAD = (AHB_DIV2 ? CLOCK_MHZ / 2U : CLOCK_MHZ) * 1000U - 1U;
  SysTick->VAL = 0;
  SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
  __enable_irq();
#endif
  bench_loop();
  for (;;) {}
}
