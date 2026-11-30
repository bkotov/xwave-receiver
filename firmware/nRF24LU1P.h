/*
  Copyright (C) 2016 Bastille Networks

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/


#ifndef NRF24LU1P_H
#define NRF24LU1P_H

#include <stdint.h>

inline void delay_us(uint16_t us) {
    do {
        __asm
            nop
            nop
            nop
            nop
        __endasm;
    } while (--us);
}

// Special function registers
__sfr __at (0xE6) rfctl;          // ref: nRF24LU1+ Product Spec, Section 6.5.1, Table 20
__sfr __at (0xa3) XWAVE_CLKCTL;
__sfr __at (0x90) rfcon;          // ref: nRF24LU1+ Product Spec, Section 6.5.1, Table 21
__sfr __at (0xA0) usbcon;         // ref: nRF24LU1+ Product Spec, Section 7.3, Table 24
__sfr __at (0xF2) AESIV;          // ref: nRF24LU1+ Product Spec, Section 8.2, Table 70
__sfr __at (0xF5) AESIA1;         // ref: nRF24LU1+ Product Spec, Section 8.2, Table 71
__sfr __at (0xE5) RFDAT;          // ref: nRF24LU1+ Product Spec, Section 15.1.2, Table 108
__sfr __at (0xAB) REGXH;          // ref: nRF24LU1+ Product Spec, Section 19.3.6, Table 129
__sfr __at (0xAC) REGXL;          // ref: nRF24LU1+ Product Spec, Section 19.3.6, Table 129
__sfr __at (0xAD) REGXC;          // ref: nRF24LU1+ Product Spec, Section 19.3.6, Table 129
__sfr __at (0xA8) ien0;           // ref: nRF24LU1+ Product Spec, Section 22.4.1, Table 139

__sfr __at (0xB8) ien1;

// SFR bits
__sbit __at (0x90) rfce;          // ref: nRF24LU1+ Product Spec, Section 6.5.1, Table 21
__sbit __at (0x91) rfcsn;         // ref: nRF24LU1+ Product Spec, Section 6.5.1, Table 21
__sbit __at (0xC1) RFIRQ;          // IRCON.1, auto-cleared when vector 9 is taken
__sbit __at (0xC0) RFRDY;         // ref: nRF24LU1+ Product Spec, Section 22.4.4, Table 146

// Memory mapped register
#define __xreg(A) (*((volatile __xdata uint8_t *)A))

// Memory mapped registers
#define binstaddr  __xreg(0xC788) // ref: nRF24LU1+ Product Spec, Section 7.3, Table 26
#define bin1addr   __xreg(0xC789) // ref: nRF24LU1+ Product Spec, Section 7.3, Table 26
#define bin2addr   __xreg(0xC78A) // ref: nRF24LU1+ Product Spec, Section 7.3, Table 26
#define bin3addr   __xreg(0xC78B)
#define in3cs      __xreg(0xC7BA)
#define in3bc      __xreg(0xC7BB)
#define out0bc     __xreg(0xC7C5)
#define in0bc      __xreg(0xC7B5) // ref: nRF24LU1+ Product Spec, Section 7.3, Table 26
#define in2cs      __xreg(0xC7B8)
#define in2bc      __xreg(0xC7B9)
#define in1bc      __xreg(0xC7B7) // ref: nRF24LU1+ Product Spec, Section 7.3, Table 26
#define usbirq     __xreg(0xC7AB) // ref: nRF24LU1+ Product Spec, Section 7.9.10, Table 44
#define ep0cs      __xreg(0xC7B4) // ref: nRF24LU1+ Product Spec, Section 7.9.14, Table 48
#define in1cs      __xreg(0xC7B6) // ref: nRF24LU1+ Product Spec, Section 7.9.16, Table 50
#define usbcs      __xreg(0xC7D6) // ref: nRF24LU1+ Product Spec, Section 7.9.19, Table 55
#define inbulkval  __xreg(0xC7DE) // ref: nRF24LU1+ Product Spec, Section 7.9.24, Table 60
#define outbulkval __xreg(0xC7DF) // ref: nRF24LU1+ Product Spec, Section 7.9.25, Table 61
#define inisoval   __xreg(0xC7E0) // ref: nRF24LU1+ Product Spec, Section 7.9.26, Table 62
#define outisoval  __xreg(0xC7E1) // ref: nRF24LU1+ Product Spec, Section 7.9.27, Table 63

// XDATA buffers
static volatile __xdata uint8_t __at (0xC6C0) out0buf[64];
static volatile __xdata uint8_t __at (0xC700) in0buf[64];
static volatile __xdata uint8_t __at (0xC680) in1buf[64];
static volatile __xdata uint8_t __at (0xC600) in2buf[64];
static volatile __xdata uint8_t __at (0xC580) in3buf[64];
static volatile __xdata uint8_t __at (0xC7E8) setupbuf[8];

/*************************************
 * Radio SPI registers and constants *
 *************************************/

// Radio settings used by the receiver
enum {
    PRIM_RX = 0x01,
    PWR_UP = 0x02,
    ENRX_P0 = 0x01,
    ENRX_P1 = 0x02,
    AW_5 = 0x03,
    RX_DR = 0x40,
    TX_DS = 0x20,
    MAX_RT = 0x10,
};

// nRF24 SPI commands
enum nrf24_command
{
  W_REGISTER       = 0x20,
  R_RX_PAYLOAD     = 0x61,
  W_TX_PAYLOAD     = 0xA0,
  FLUSH_TX         = 0xE1,
  FLUSH_RX         = 0xE2,
};

// nRF24 registers
enum nrf24_register
{
  CONFIG      = 0x00,
  EN_AA       = 0x01,
  EN_RXADDR   = 0x02,
  SETUP_AW    = 0x03,
  SETUP_RETR  = 0x04,
  RF_CH       = 0x05,
  RF_SETUP    = 0x06,
  STATUS      = 0x07,
  RX_ADDR_P0  = 0x0A,
  TX_ADDR     = 0x10,
  RX_PW_P0    = 0x11,
  RX_PW_P1    = 0x12,
  FIFO_STATUS = 0x17,
  DYNPD       = 0x1C,
  FEATURE     = 0x1D,
};

#endif
