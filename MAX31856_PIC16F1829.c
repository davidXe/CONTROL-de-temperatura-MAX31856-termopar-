
//Power-up ? esperar POR (VDD > 2.85 V) ? configurar SPI (=5 MHz, CPOL=1)
//? escribir registros: tipo TC, filtro 50/60 Hz, modo, fallas, ganancia
// [1-shot: iniciar conversión] ? esperar t_CONV (o DRDY)
// leer registro temperatura termopar (19 bits) + CJC (14 bits) + estado/fallas
// escalar: T = código × 0.0078125 °C (TC) / × 0.015625 °C (CJC)
// verificar FAULT ? repetir según modo (1-shot o auto-conversion)
#include <16F1829.h>
#device ADC=10
#fuses NOWDT, NOMCLR, PUT, BROWNOUT, PROTECT
#use delay(crystal=16000000)       // oscilador interno 16 MHz
///////////////////////////////////////////////////////////////////////////////
#define MAX31856_default_TC_TYPE    MAX31856_TC_K
#define MAX31856_default_FILTER50  0
#define MAX31856_default_OCFAULT   MAX31856_CR0_OCFAULT0
//=============================================================================
#define LCD_RS_PIN                  PIN_A0
#define LCD_RW_PIN                  PIN_A1
#define LCD_ENABLE_PIN              PIN_A2
#define LCD_DATA4                   PIN_B4
#define LCD_DATA5                   PIN_B5
#define LCD_DATA6                   PIN_B6
#define LCD_DATA7                   PIN_B7
//=============================================================================
//  DRIVER MAX31856 Y LCD 16x2 (unidad unica CCS)
//=============================================================================
#include <lcd.c> 
#include "max31856.h"
#include "max31856.c"
///////////////////////////////////////////////////////////////////////////////
unsigned int8 status;
signed int32 tc_centi;
signed int32 cj_centi;
///////////////////////////////////////////////////////////////////////////////
void max31856_write_all_registers(unsigned int8 *regs);
void max31856_read_raw_measurement(signed int32 *tc_code_1_128C,signed int16 *cj_code_1_64C,unsigned int8 *status);
void max31856_codes_to_celsius(signed int32 tc_code_1_128C,signed int16 cj_code_1_64C,float *tc_c,float *cj_c);
void max31856_lcd_show_tc(signed int32 tc_code_1_128C);
void max31856_lcd_show_tc_centi(signed int32 tc_centi);
///////////////////////////////////////////////////////////////////////////////
void max31856_write_all_registers(unsigned int8 *regs)
{
   unsigned int8 config[MAX31856_REG_CJTO];
   unsigned int8 i;
   unsigned int8 cr0_safe;
   /*Detener conversiones durante la actualización,sin disparar 1SHOT.*/
   cr0_safe=(unsigned int8)(regs[MAX31856_REG_CR0] &
   ~(MAX31856_CR0_CMODE |
   MAX31856_CR0_1SHOT |
   MAX31856_CR0_FAULTCLR));
   max31856_write_reg(MAX31856_REG_CR0,cr0_safe);
   /*Preparar CR1..CJTO;escribir en cero los bits reservados.*/
   for(i=0;i<MAX31856_REG_CJTO;i++){config[i]=regs[MAX31856_REG_CR1+i];}
   config[0]&=0x7F;/*CR1: bit 7 reservado*/
   config[1]&=0x3F;/*MASK: bits 7:6 reservados*/
   max31856_write_regs(MAX31856_REG_CR1,config,
   MAX31856_REG_CJTO-MAX31856_REG_CR1+1);
   /*CJTH/CJTL son escribibles solo con el sensor interno deshabilitado.*/
   if(regs[MAX31856_REG_CR0]&MAX31856_CR0_CJDIS)
   {
      max31856_write_regs(MAX31856_REG_CJTH,
      &regs[MAX31856_REG_CJTH],2);
   }
   /*Restaurar CR0 al final;1SHOT,si está solicitado,se dispara al subir CS.*/
   max31856_write_reg(MAX31856_REG_CR0,regs[MAX31856_REG_CR0]);
}
///////////////////////////////////////////////////////////////////////////////
void max31856_read_raw_measurement(signed int32 *tc_code_1_128C,signed int16 *cj_code_1_64C,unsigned int8 *status)
{
   unsigned int8 b[6];
   signed int32 tc_raw;
   signed int32 cj_raw;
   /*CJTH,CJTL,LTCBH,LTCBM,LTCBL y SR en una sola lectura.*/
   max31856_read_regs(MAX31856_REG_CJTH,b,6);
   /*CJC: código de 14 bits en formato de 16 bits,con 2 bits bajos en cero.*/
   cj_raw=((signed int32)b[0]<<8)|(signed int32)b[1];
   if(cj_raw&0x8000)
   {
      cj_raw-=0x10000;
   }
   *cj_code_1_64C=(signed int16)(cj_raw/4);
   /*Termopar: 19 bits con signo alineados en LTCBH:LTCBM:LTCBL.*/
   tc_raw=((signed int32)b[2]<<16)|
   ((signed int32)b[3]<<8)|
   (signed int32)b[4];
   tc_raw&=0x00FFFFE0;/*LTCBL[4:0] no se usan.*/
   if(tc_raw&0x00800000)
   {
      tc_raw-=0x01000000;/*Extensión de signo desde 24 bits.*/
   }
   *tc_code_1_128C=tc_raw/32;
   *status=b[5];
}
///////////////////////////////////////////////////////////////////////////////
void max31856_codes_to_celsius(signed int32 tc_code_1_128C,signed int16 cj_code_1_64C,float *tc_c,float *cj_c)
{
   *tc_c=(float)tc_code_1_128C*0.0078125;
   *cj_c=(float)cj_code_1_64C*0.015625;
}
///////////////////////////////////////////////////////////////////////////////
void max31856_lcd_show_tc_centi(signed int32 tc_centi)
{
   lcd_gotoxy(1,1);
   printf(LCD_PUTC,"TEMP_%3.2wC  ",tc_centi);
}
///////////////////////////////////////////////////////////////////////////////
void max31856_set_tc_thresholds(signed int16 high_c,signed int16 low_c)
{
   unsigned int8 buf[4];
   signed int32 high_code;
   signed int32 low_code;

   /* El registro usa 16 LSB por grado Celsius, en complemento a dos. */
   high_code = (signed int32)high_c * 16;
   low_code  = (signed int32)low_c * 16;

   buf[0] = (unsigned int8)((unsigned int32)high_code >> 8);
   buf[1] = (unsigned int8)high_code;
   buf[2] = (unsigned int8)((unsigned int32)low_code >> 8);
   buf[3] = (unsigned int8)low_code;

   /* Escribe LTHFTH, LTHFTL, LTLFTH y LTLFTL consecutivamente. */
   max31856_write_regs(MAX31856_REG_LTHFTH, buf, 4);
}
///////////////////////////////////////////////////////////////////////////////
void max31856_lcd_show_faults(void)
{
   unsigned int8 status;
   status=max31856_read_reg(MAX31856_REG_SR);
   
   lcd_gotoxy(1,2);
   //lcd_putc('\f');
   if(status&MAX31856_SR_CJRANGE)     {printf(LCD_PUTC,"CJRANGE     ");}
   ELSE if(status&MAX31856_SR_TCRANGE){printf(LCD_PUTC,"TCRANGE     ");}
   ELSE if(status&MAX31856_SR_CJHIGH) {printf(LCD_PUTC,"Cold-J HIGH ");}
   ELSE if(status&MAX31856_SR_CJLOW)  {printf(LCD_PUTC,"Cold-J LOW  ");}
   ELSE if(status&MAX31856_SR_OVUV)   {printf(LCD_PUTC,"OVER-VOLT   ");}
   ELSE if(status&MAX31856_SR_OPEN)   {printf(LCD_PUTC,"OPEN-TC     ");}
   ELSE if(status&MAX31856_SR_TCHIGH) {printf(LCD_PUTC,"Temp. HIGH  ");}
   ELSE IF(status&MAX31856_SR_TCLOW)  {printf(LCD_PUTC,"Temp. LOW   ");}
   ELSE                               {printf(LCD_PUTC,"RANGE OK    ");}
}
//PRINCIPAL////////////////////////////////////////////////////////////////////
void main(void)
{
   lcd_init();
   max31856_init();//También inicializa los pines del MAX31856.
   max31856_set_tc_thresholds(200, 100);  // Alarma >500 °C o <100 °C
   ////////////////////////////////////////////////////////////////////////////
   while(TRUE)
   {
      delay_ms(300);
      //DRDY activo en bajo: hay una lectura nueva disponible.
      if(!input(MAX31856_DRDY_PIN))
      {
          max31856_lcd_show_faults();
          max31856_read_measurement(&tc_centi,&cj_centi,&status);
          max31856_lcd_show_tc_centi(tc_centi);
      }
   }
}
