
///////////////////////////////////////////////////////////////////////////////
//  max31856.h
//  Driver SPI (bit-bang, modo 1) para MAX31856
//  Convertidor termopar -> digital de 19 bits, PIC16F1829 + CCS C V5.115
//
//  ORDEN DE USO EN EL ARCHIVO PRINCIPAL (unidad unica de compilacion CCS):
//      #include <16F1829.h>
//      #use delay(internal=16000000)
//      #include "max31856.h"
//      #include "max31856.c"
//
//  El MAX31856 usa SPI con CPHA=1. Con CPOL=0 (SCLK en reposo bajo) es
//  MODE=1: el MAX31856 captura SDI en el flanco de bajada de SCLK y el PIC
//  muestrea SDO en el flanco de subida. El direccionamiento es MSB primero.
//  A7=0 -> lectura, A7=1 -> escritura. La direccion se autoincrementa.
//
//  Pines por defecto (segun esquema Proteus PIC16F1829 + MAX31856 + LCD16x2):
//      CS    -> RC4 (pin 6)
//      SCK   -> RC5 (pin 5)
//      SDI   -> RC6 (pin 8)   PIC salida -> MAX31856 entrada SDI
//      SDO   -> RC7 (pin 9)   MAX31856 salida SDO -> PIC entrada
//      DRDY  -> RC2 (pin 14)  conectado; el firmware usa Timer1 para leer
//      FAULT -> RC3 (pin 7)   activo bajo, pull-up externo 10k; se consulta
//                             por polling porque RC3 no tiene int/IOC
//  El bus SPI del esquema esta en RC4..RC7, por lo que se usa bit-bang en
//  lugar del modulo SPI1 por hardware (que esta en RB4/RB6/RC7).
//  Todos los pines se pueden redefinir antes de incluir este archivo.
///////////////////////////////////////////////////////////////////////////////
#ifndef MAX31856_H
#define MAX31856_H
//=============================================================================
//  CONFIGURACION DE PINES (redefinibles antes de este include)
//=============================================================================
#ifndef MAX31856_CS_PIN
#define MAX31856_CS_PIN             PIN_C4
#endif
#ifndef MAX31856_SCK_PIN
#define MAX31856_SCK_PIN            PIN_C5
#endif
#ifndef MAX31856_SDI_PIN
#define MAX31856_SDI_PIN            PIN_C6   // PIC -> MAX SDI (MOSI)
#endif
#ifndef MAX31856_SDO_PIN
#define MAX31856_SDO_PIN            PIN_C7   // MAX SDO -> PIC (MISO)
#endif
#ifndef MAX31856_DRDY_PIN
#define MAX31856_DRDY_PIN           PIN_C2
#endif
#ifndef MAX31856_FAULT_PIN
#define MAX31856_FAULT_PIN          PIN_C3
#endif
//=============================================================================
//  MAPA DE REGISTROS (Tabla 6 del datasheet, Rev. 0)
//=============================================================================
#define MAX31856_REG_CR0            0x00  // R/W Configuracion 0
#define MAX31856_REG_CR1            0x01  // R/W Configuracion 1
#define MAX31856_REG_MASK           0x02  // R/W Mascara de fallos
#define MAX31856_REG_CJHF           0x03  // R/W Umbral alto de union fria (C)
#define MAX31856_REG_CJLF           0x04  // R/W Umbral bajo de union fria (C)
#define MAX31856_REG_LTHFTH         0x05  // R/W Umbral alto TC, MSB
#define MAX31856_REG_LTHFTL         0x06  // R/W Umbral alto TC, LSB
#define MAX31856_REG_LTLFTH         0x07  // R/W Umbral bajo TC, MSB
#define MAX31856_REG_LTLFTL         0x08  // R/W Umbral bajo TC, LSB
#define MAX31856_REG_CJTO           0x09  // R/W Offset de union fria (0.0625 C/LSB)
#define MAX31856_REG_CJTH           0x0A  // R/W* Temperatura union fria, MSB
#define MAX31856_REG_CJTL           0x0B  // R/W* Temperatura union fria, LSB
#define MAX31856_REG_LTCBH          0x0C  // R   Temperatura linealizada TC, byte 2
#define MAX31856_REG_LTCBM          0x0D  // R   Temperatura linealizada TC, byte 1
#define MAX31856_REG_LTCBL          0x0E  // R   Temperatura linealizada TC, byte 0
#define MAX31856_REG_SR             0x0F  // R   Estado de fallos
///////////////////////////////////////////////////////////////////////////////
#define MAX31856_REG_COUNT          16
#define MAX31856_REG_WRITABLE       10    // 00h..09h siempre R/W
///////////////////////////////////////////////////////////////////////////////
#define MAX31856_SPI_WRITE_BIT      0x80
#define MAX31856_SPI_ADDR_MASK      0x7F
// (*) CJTH/CJTL son de solo lectura mientras el sensor de union fria interna
//     este habilitado (CJ=0 en CR0, valor por defecto). Si se deshabilita el
//     sensor (CJ=1), pasan a ser R/W para escribir una temperatura externa.
//=============================================================================
//  REGISTRO CR0 (00h/80h)
//=============================================================================
#define MAX31856_CR0_CMODE          0x80  // 1 = conversion automatica continua
#define MAX31856_CR0_1SHOT          0x40  // 1 = una conversion (se autoborra)
#define MAX31856_CR0_OCFAULT1       0x20  // OCFAULT[1]
#define MAX31856_CR0_OCFAULT0       0x10  // OCFAULT[0]
#define MAX31856_CR0_CJDIS          0x08  // bit CJ: 1 = deshabilita sensor union fria
#define MAX31856_CR0_FAULTMODE      0x04  // 1 = modo interrupcion de fallos
#define MAX31856_CR0_FAULTCLR       0x02  // 1 = borra estado de fallos
#define MAX31856_CR0_FILTER50       0x01  // 1 = filtro 50 Hz ; 0 = 60 Hz
//=============================================================================
//  REGISTRO CR1 (01h/81h)
//=============================================================================
#define MAX31856_CR1_AVGSEL_MASK    0x70
#define MAX31856_CR1_TYPE_MASK      0x0F
#define MAX31856_TC_B               0x00
#define MAX31856_TC_E               0x01
#define MAX31856_TC_J               0x02
#define MAX31856_TC_K               0x03
#define MAX31856_TC_N               0x04
#define MAX31856_TC_R               0x05
#define MAX31856_TC_S               0x06
#define MAX31856_TC_T               0x07
#define MAX31856_TC_VOLT_GAIN8      0x08  // modo tension, ganancia 8
#define MAX31856_TC_VOLT_GAIN32     0x0C  // modo tension, ganancia 32
//=============================================================================
//  REGISTRO MASK (02h/82h): 1 = fallo enmascarado en el pin FAULT
//=============================================================================
#define MAX31856_MASK_CJHIGH        0x20
#define MAX31856_MASK_CJLOW         0x10
#define MAX31856_MASK_TCHIGH        0x08
#define MAX31856_MASK_TCLOW         0x04
#define MAX31856_MASK_OVUV          0x02
#define MAX31856_MASK_OPEN          0x01
//=============================================================================
//  REGISTRO SR (0Fh): estado de fallos
//=============================================================================
#define MAX31856_SR_CJRANGE         0x80  // union fria fuera de rango
#define MAX31856_SR_TCRANGE         0x40  // termopar fuera de rango
#define MAX31856_SR_CJHIGH          0x20  // union fria > umbral alto
#define MAX31856_SR_CJLOW           0x10  // union fria < umbral bajo
#define MAX31856_SR_TCHIGH          0x08  // TC > umbral alto
#define MAX31856_SR_TCLOW           0x04  // TC < umbral bajo
#define MAX31856_SR_OVUV            0x02  // sobretension/subtension en T+/T-
#define MAX31856_SR_OPEN            0x01  // termopar abierto
//=============================================================================
//  VALORES POR DEFECTO DE LA APLICACION (redefinibles antes del include)
//=============================================================================
#ifndef MAX31856_default_TC_TYPE
#define MAX31856_default_TC_TYPE    MAX31856_TC_K
#endif
#ifndef MAX31856_default_FILTER50
#define MAX31856_default_FILTER50   0
#endif
#ifndef MAX31856_default_OCFAULT
// Tabla 4 del datasheet (OCFAULT1:OCFAULT0):
//   00 = deteccion de termopar abierto deshabilitada
//   01 = habilitada cada 16 conversiones, RS < 5k
//   10 = habilitada cada 16 conv., 40k > RS > 5k, constante de tiempo < 2 ms
//   11 = habilitada cada 16 conv., 40k > RS > 5k, constante de tiempo > 2 ms
#define MAX31856_default_OCFAULT    MAX31856_CR0_OCFAULT0
#endif
///////////////////////////////////////////////////////////////////////////////
void          max31856_pins_init(void);
void          max31856_write_regs(unsigned int8 addr, unsigned int8 *buf,unsigned int8 len);
void          max31856_read_regs(unsigned int8 addr, unsigned int8 *buf,unsigned int8 len);
unsigned int8 max31856_read_reg(unsigned int8 addr);
void          max31856_write_reg(unsigned int8 addr, unsigned int8 value);
void          max31856_read_all(unsigned int8 *regs);
void          max31856_write_all_writable(unsigned int8 *regs);
// --- Inicializacion, prueba de registros y medicion ------------------------
void          max31856_init(void);
unsigned int8 max31856_register_test(void);
void          max31856_set_thresholds(signed int16 tc_high_c,signed int16 tc_low_c,signed int16 cj_high_c,signed int16 cj_low_c);
void          max31856_read_measurement(signed int32 *tc_centi,signed int32 *cj_centi,unsigned int8 *status);
void max31856_set_tc_thresholds(signed int16 high_c,signed int16 low_c);
#endif // MAX31856_H
