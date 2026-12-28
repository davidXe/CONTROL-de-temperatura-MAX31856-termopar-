///////////////////////////////////////////////////////////////////////////////
//  max31856.c
//  Implementacion del driver SPI (bit-bang, modo 1) para MAX31856.
//  Se incluye desde el archivo principal (unidad unica de compilacion CCS):
//      #include "max31856.c"
///////////////////////////////////////////////////////////////////////////////

#include "max31856.h"

//=============================================================================
//  CAPA FISICA SPI (BIT-BANG, CPOL=0 / CPHA=1 -> MODE 1)
//  El MAX31856 detecta CPOL=0 al bajar CS con SCK en bajo (Tabla 5):
//    - SDI se captura en el flanco de BAJADA de SCK; el PIC cambia SDI con
//      SCK bajo, con tiempo de establecimiento antes del flanco de bajada.
//    - SDO se actualiza tras el flanco de BAJADA de SCK y el PIC lo muestrea
//      en el flanco de SUBIDA (con SCK alto).
//  - CS se controla manualmente con MAX31856_CS_PIN (activo bajo).
//  - SDI (MOSI) es salida del PIC; SDO (MISO) es entrada.
//  - SCLK en reposo bajo. Cada bit:
//        1) se coloca el bit en SDI con SCK bajo
//        2) SCK sube   -> el PIC muestrea SDO (SCK alto)
//        3) SCK baja   -> el MAX31856 captura SDI y desplaza el siguiente SDO
//  Con delay_us(1) el reloj queda muy por debajo del maximo de 5 MHz.
//=============================================================================
void max31856_pins_init(void)
{
   output_high(MAX31856_CS_PIN);        // MAX31856 deshabilitado
   output_low(MAX31856_SCK_PIN);        // reloj en reposo bajo (CPOL=0)
   output_low(MAX31856_SDI_PIN);
   output_float(MAX31856_SDO_PIN);      // MISO entrada
   input(MAX31856_DRDY_PIN);            // entradas (configura TRIS)
   input(MAX31856_FAULT_PIN);
   delay_us(5);
}

static unsigned int8 max31856_spi_byte(unsigned int8 data)
{
   unsigned int8 i;
   unsigned int8 in;

   in = 0;
   for (i = 0; i < 8; i++)
   {
      output_bit(MAX31856_SDI_PIN, (data & 0x80) != 0);
      data <<= 1;
      delay_us(1);

      output_high(MAX31856_SCK_PIN);
      delay_us(1);

      in <<= 1;
      if (input(MAX31856_SDO_PIN))
      {
         in |= 0x01;
      }

      output_low(MAX31856_SCK_PIN);
      delay_us(1);
   }
   return in;
}

static void max31856_cs_low(void)
{
   output_low(MAX31856_CS_PIN);
   delay_us(2);                         // tCC: CS bajo -> primer flanco SCK
}

static void max31856_cs_high(void)
{
   delay_us(2);                         // tCWH: ultimo flanco SCK -> CS alto
   output_high(MAX31856_CS_PIN);
   delay_us(2);                         // tCWH: CS inactivo entre tramas
}

//=============================================================================
//  LECTURA / ESCRITURA DE REGISTROS
//=============================================================================
void max31856_read_regs(unsigned int8 addr, unsigned int8 *buf,
                        unsigned int8 len)
{
   unsigned int8 i;

   max31856_cs_low();
   (void)max31856_spi_byte((unsigned int8)(addr & MAX31856_SPI_ADDR_MASK));
   for (i = 0; i < len; i++)
   {
      buf[i] = max31856_spi_byte(0xFF); // 0xFF = byte dummy para generar SCK
   }
   max31856_cs_high();
}
///////////////////////////////////////////////////////////////////////////////
void max31856_write_regs(unsigned int8 addr, unsigned int8 *buf,
                         unsigned int8 len)
{
   unsigned int8 i;

   max31856_cs_low();
   (void)max31856_spi_byte((unsigned int8)(MAX31856_SPI_WRITE_BIT |
                                           (addr & MAX31856_SPI_ADDR_MASK)));
   for (i = 0; i < len; i++)
   {
      (void)max31856_spi_byte(buf[i]);
   }
   max31856_cs_high();
}
///////////////////////////////////////////////////////////////////////////////
unsigned int8 max31856_read_reg(unsigned int8 addr)
{
   unsigned int8 value;

   max31856_read_regs(addr, &value, 1);
   return value;
}
///////////////////////////////////////////////////////////////////////////////
void max31856_write_reg(unsigned int8 addr, unsigned int8 value)
{
   max31856_write_regs(addr, &value, 1);
}
///////////////////////////////////////////////////////////////////////////////
void max31856_read_all(unsigned int8 *regs)
{
   // Una sola trama multibyte: 00h..0Fh con autoincremento de direccion.
   // Los bytes 0Ch..0Eh quedan consecutivos y coherentes entre si.
   max31856_read_regs(MAX31856_REG_CR0, regs, MAX31856_REG_COUNT);
}
///////////////////////////////////////////////////////////////////////////////
void max31856_write_all_writable(unsigned int8 *regs)
{
   // Escribe 00h..09h en una sola trama. Si CR0 tiene 1SHOT=1, la conversion
   // se dispara cuando CS sube al final de la trama (ver datasheet).
   max31856_write_regs(MAX31856_REG_CR0, regs, MAX31856_REG_WRITABLE);
}

//=============================================================================
//  UMBRALES DE FALLO
//  - CJHF/CJLF: enteros con signo en grados C (1 C/LSB).
//  - LTHFTH/LTHFTL y LTLFTH/LTLFTL: 16 bits con signo, 16 LSB por grado C
//    (resolucion 0.0625 C), mismo formato que la temperatura linealizada.
//=============================================================================
void max31856_set_thresholds(signed int16 tc_high_c,signed int16 tc_low_c,signed int16 cj_high_c,signed int16 cj_low_c)
{
   unsigned int8 buf[6];
   signed int32 code;

   buf[0] = (unsigned int8)cj_high_c;
   buf[1] = (unsigned int8)cj_low_c;

   code = (signed int32)tc_high_c * 16;
   buf[2] = (unsigned int8)((unsigned int32)code >> 8);
   buf[3] = (unsigned int8)code;

   code = (signed int32)tc_low_c * 16;
   buf[4] = (unsigned int8)((unsigned int32)code >> 8);
   buf[5] = (unsigned int8)code;

   max31856_write_regs(MAX31856_REG_CJHF, buf, 6);
}
//=============================================================================
//  INICIALIZACION PARA MEDICION CONTINUA
//  - Termopar K, 1 muestra, filtro 60 Hz, sensor de union fria interno.
//  - Conversion automatica continua (CMODE=1).
//  - Deteccion de termopar abierto cada 16 conversiones (OCFAULT=01).
//  - Mascara 3Ch: los umbrales no activan el pin FAULT, pero OPEN y OV/UV si.
//  - Modo comparador: FAULT y SR reflejan el estado actual del fallo.
//=============================================================================
void max31856_init(void)
{
   unsigned int8 cr0;

   max31856_pins_init();
   delay_ms(5);

   // Detener conversiones antes de cambiar CR1 y umbrales.
   max31856_write_reg(MAX31856_REG_CR0, 0x00);

   // CR1: tipo de termopar y promediado (AVGSEL=000 -> 1 muestra).
   max31856_write_reg(MAX31856_REG_CR1,(unsigned int8)(MAX31856_DEFAULT_TC_TYPE & MAX31856_CR1_TYPE_MASK));

   // Mascara: umbrales enmascarados en el pin FAULT; OPEN y OV/UV activos.
   max31856_write_reg(MAX31856_REG_MASK,(unsigned int8)(MAX31856_MASK_CJHIGH |MAX31856_MASK_CJLOW |MAX31856_MASK_TCHIGH |MAX31856_MASK_TCLOW));

   // Rangos completos: termopar tipo K -270..+1372 C, union fria -55..+125 C.
   // El bit TC Range del SR sigue indicando fuera de rango del tipo elegido.
   max31856_set_thresholds(1372, -270, 125, -55);

   // Offset de union fria = 0 C.
   max31856_write_reg(MAX31856_REG_CJTO, 0x00);

   // CR0 final: conversion continua + deteccion de abierto + filtro elegido.
   cr0 = (unsigned int8)(MAX31856_CR0_CMODE | MAX31856_DEFAULT_OCFAULT);
#if (MAX31856_DEFAULT_FILTER50 != 0)
   cr0 |= MAX31856_CR0_FILTER50;
#endif
   max31856_write_reg(MAX31856_REG_CR0, cr0);

   // Primera conversion (peor caso ~143 ms a 60 Hz, + deteccion de abierto).
   delay_ms(200);
}

//=============================================================================
//  PRUEBA DE LECTURA/ESCRITURA DE TODOS LOS REGISTROS R/W (00h..09h)
//  Debe llamarse con el MAX31856 detenido (CR0=00h). Guarda los valores
//  originales, escribe un patron en cada registro, lo lee de vuelta, restaura
//  el valor original y verifica la restauracion.
//  Devuelve el numero de discrepancias (0 = todo OK).
//  Los registros 0Ah..0Fh son de solo lectura (0Ah/0Bh solo se vuelven R/W si
//  se deshabilita el sensor interno de union fria), por lo que no se escriben.
//=============================================================================
unsigned int8 max31856_register_test(void)
{
   unsigned int8 saved[MAX31856_REG_WRITABLE];
   unsigned int8 check[MAX31856_REG_WRITABLE];
   unsigned int8 i;
   unsigned int8 pattern;
   unsigned int8 rd;
   unsigned int8 errors;

   errors = 0;

   // Guardar 00h..09h en una lectura multibyte.
   max31856_read_regs(MAX31856_REG_CR0, saved, MAX31856_REG_WRITABLE);

   for (i = 0; i < MAX31856_REG_WRITABLE; i++)
   {
      // Patrones seguros: no disparan 1SHOT ni CMODE en CR0; no usan bits
      // reservados en CR1 (D7) ni en MASK (D7:D6).
      if (i == MAX31856_REG_CR0)
      {
         pattern = 0x14;              // OCFAULT=01, modo interrupcion, 60 Hz
      }
      else if (i == MAX31856_REG_CR1)
      {
         pattern = 0x27;              // AVGSEL=010 (8 muestras), tipo T (0111)
      }
      else if (i == MAX31856_REG_MASK)
      {
         pattern = 0x2A;              // solo bits D5:D0
      }
      else
      {
         pattern = (unsigned int8)(0x55 ^ (i * 0x11));
      }

      max31856_write_reg(i, pattern);
      rd = max31856_read_reg(i);
      if (rd != pattern)
      {
         errors++;
      }

      max31856_write_reg(i, saved[i]);
      rd = max31856_read_reg(i);
      if (rd != saved[i])
      {
         errors++;
      }
   }

   // Verificacion final de los 10 registros restaurados.
   max31856_read_regs(MAX31856_REG_CR0, check, MAX31856_REG_WRITABLE);
   for (i = 0; i < MAX31856_REG_WRITABLE; i++)
   {
      if (check[i] != saved[i])
      {
         errors++;
      }
   }

   return errors;
}

//=============================================================================
//  LECTURA DE TEMPERATURA Y ESTADO
//  Una sola trama multibyte desde 0Ah hasta 0Fh:
//    0Ah/0Bh -> union fria (16 bits con signo, 1/256 C por LSB)
//    0Ch..0Eh -> termopar linealizado (24 bits con signo, 1/4096 C por LSB)
//    0Fh -> estado de fallos
//
//  Temperatura del termopar: los 3 bytes forman un valor de 24 bits
//  justificado a la izquierda; el valor real en C es raw24 / 4096. Se
//  devuelve en centi-grados C (0.01 C) con redondeo, sin punto flotante.
//  Union fria: raw16 / 256 C; se devuelve en centi-grados C.
//=============================================================================
void max31856_read_measurement(signed int32 *tc_centi,
                               signed int32 *cj_centi,
                               unsigned int8 *status)
{
   unsigned int8 b[6];
   signed int32 raw24;
   signed int32 raw16;
   signed int32 tmp;

   // 0Ah=CJTH, 0Bh=CJTL, 0Ch=LTCBH, 0Dh=LTCBM, 0Eh=LTCBL, 0Fh=SR
   max31856_read_regs(MAX31856_REG_CJTH, b, 6);

   // --- Union fria: 16 bits con signo, 1/256 C ----------------------------
   raw16 = ((signed int32)b[0] << 8) | (signed int32)b[1];
   if (raw16 & 0x8000)
   {
      raw16 -= 0x10000;                  // extension de signo a 32 bits
   }
   tmp = raw16 * 25;                     // centi-C = raw16 * 100 / 256 = *25/64
   if (tmp >= 0)
   {
      tmp += 32;
   }
   else
   {
      tmp -= 32;
   }
   *cj_centi = tmp / 64;

   // --- Termopar: 24 bits con signo, 1 C = 4096 ----------------------------
   // Tabla 3: bits 4:0 de LTCBL no se usan (X); se fuerzan a 0.
   raw24 = ((signed int32)b[2] << 16) |
           ((signed int32)b[3] << 8) |
           (signed int32)b[4];
   raw24 &= (signed int32)0xFFFFFFE0;
   if (raw24 & 0x00800000)
   {
      raw24 |= (signed int32)0xFF000000; // extension de signo a 32 bits
   }
   tmp = raw24 * 25;                     // centi-C = raw24 * 100 / 4096 = *25/1024
   if (tmp >= 0)
   {
      tmp += 512;
   }
   else
   {
      tmp -= 512;
   }
   *tc_centi = tmp / 1024;

   *status = b[5];
}
