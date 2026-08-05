.. zephyr:board:: handbrake_f103

Generic USB Dual-Hall Handbrake
###############################

Overview
********

The ``handbrake_f103`` board definition supports a generic USB handbrake PCB
built around an STM32F103x8-compatible microcontroller. The board has two
analog Hall-effect sensors, a native USB full-speed connection, and an SWD
programming interface.

.. figure:: images/board.png
   :align: center
   :alt: Generic USB dual-Hall handbrake PCB

   Generic USB dual-Hall handbrake PCB.

Hardware
********

The board provides the following hardware:

* Arm Cortex-M3 STM32F103x8-compatible microcontroller
* 64 KiB internal flash at ``0x08000000``
* 20 KiB SRAM at ``0x20000000``
* 8 MHz high-speed external crystal
* USB full-speed device interface
* Two analog Hall-effect sensor inputs
* SWD programming and debugging interface

The 20 KiB SRAM size was confirmed using non-aliased debugger writes and
readbacks across the complete configured address range.

Connections and IOs
*******************

The board definition configures these signals:

+----------------+-------------------------+
| Function       | Pin                     |
+================+=========================+
| Hall sensor 0  | PA6 / ADC1 channel 6    |
+----------------+-------------------------+
| Hall sensor 1  | PA7 / ADC1 channel 7    |
+----------------+-------------------------+
| USB D-         | PA11                    |
+----------------+-------------------------+
| USB D+         | PA12                    |
+----------------+-------------------------+
| SWDIO          | PA13                    |
+----------------+-------------------------+
| SWCLK          | PA14                    |
+----------------+-------------------------+

The Hall inputs are available through the ``zephyr,user`` devicetree node as
the named I/O channels ``hall0`` and ``hall1``. SWDIO, SWCLK, and NRST remain
available for programming and recovery.

System Clock
************

The 8 MHz external crystal drives the main PLL with a multiplication factor of
nine. This produces a 72 MHz system clock and a 48 MHz USB clock. APB1 runs at
36 MHz and APB2 runs at 72 MHz. ADC1 uses a 12 MHz clock derived from APB2.

Programming and Debugging
*************************

The board supports the J-Link and OpenOCD west runners. Connect SWDIO, SWCLK,
ground, target-voltage reference, and NRST when the selected probe supports
reset control.

Building
========

From the application repository root, build the release configuration with:

.. code-block:: console

   $ west build --pristine -b handbrake_f103 . \
       -d build/gamepad-release -- \
       -DBOARD_ROOT="$PWD" \
       -DEXTRA_CONF_FILE=gamepad-release.conf \
       -DDTC_OVERLAY_FILE=gamepad-release.overlay

Flashing with J-Link
====================

.. code-block:: console

   $ west flash -d build/gamepad-release -r jlink

The board runner selects the ``STM32F103C8`` target and uses SWD at a
conservative adapter speed.

Flashing with a Digilent JTAG-HS2
=================================

The repository provides ``tools/my-hs2.cfg`` for using a Digilent JTAG-HS2 in
SWD mode. This configuration does not provide a hardware reset signal.

.. code-block:: console

   $ west flash -d build/gamepad-release -r openocd \
       --config tools/my-hs2.cfg \
       --config target/stm32f1x.cfg \
       --verify

