// XDK linker regression: differing branch sites, sections, addends and REL14.
.text
.globl reloc_call_zero
reloc_call_zero:
  bl xdk_callback
  blr
  .space 40
.globl reloc_call_later
reloc_call_later:
  bl xdk_callback
  blr
.section .text$reloc,"xr"
  .space 20
.globl reloc_call_addend
reloc_call_addend:
  bl xdk_callback+4
  blr
.globl reloc_conditional
reloc_conditional:
  beq xdk_callback
  blr
.globl reloc_address_ha
reloc_address_ha:
  lis 3, reloc_address_data@ha
  addi 3, 3, reloc_address_data@l
  blr
.globl reloc_address_addend
reloc_address_addend:
  lis 3, (reloc_address_data+0x8000)@ha
  addi 3, 3, (reloc_address_data+0x8000)@l
  blr
.globl reloc_address_hi
reloc_address_hi:
  lis 3, reloc_address_data@h
  ori 3, 3, reloc_address_data@l
  blr
.section .data$addr,"dw"
  .space 32772
.globl reloc_address_data
reloc_address_data:
  .long 0x12345678
