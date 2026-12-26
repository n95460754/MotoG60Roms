/*
 * The phone's own microphone on a WCD937x codec, as the Moto G60 has it: the part that knows no kernel.
 *
 *   microphone -> the codec's AMIC3, fed by its microphone supply 3 -> its converter ADC2 -> SoundWire (the codec's data
 *   port 1, the TX master's port 3) -> the TX macro's decimator 0 -> the audio DSP's port 0xb037 (TX_CDC_DMA_TX_3)
 *
 * Where the numbers are from: Motorola's open kernel (android_kernel_motorola_sm6150, techpack/audio): asoc/codecs/wcd937x/
 * wcd937x.c (wcd937x_micbias_control(), wcd937x_codec_enable_adc(), wcd937x_enable_req()), asoc/codecs/bolero/tx-macro.c
 * (tx_macro_enable_dec(), tx_macro_put_dec_enum()), soc/swr-mstr-ctrl.c and soc/swrm_port_config.h
 * (tx_frame_params_superset); the port mappings (qcom,swr-port-mapping, qcom,tx_swr_ch_map) of the phone's device tree; the
 * path "amic3", which "handset-mic" and "speaker-mic" are, and the volumes, of its mixer_paths.xml.
 * The order (the decimator, then the converter, then the ports) is that of HakiOS's mic.c, which records on a phone with
 * the next codec. NOT YET RUN on a Moto G60.
 */
#ifndef WCD937X_MIC_CORE_H
#define WCD937X_MIC_CORE_H

#include <stdint.h>
#include <stdbool.h>

/* how the driver reaches the hardware; what says bool is false when the chip did not answer */
struct wcd937x_mic_ops {
	bool (*codec)(uint16_t reg, uint8_t mask, uint8_t value);       /* a register of the codec's: read, changed, read back */
	bool (*codec_read)(uint16_t reg, uint8_t *value);
	bool (*macro)(uint32_t offset, uint32_t mask, uint32_t value);  /* one of the TX macro's */
	uint32_t (*macro_read)(uint32_t offset);
	void (*port)(uint16_t reg, uint8_t value);                      /* a SoundWire register of the codec's device */
	void (*every)(uint16_t reg, uint8_t value);                     /* ... of every device on the bus */
	void (*change_bank)(uint16_t reg, uint8_t value);               /* ... the one that changes the bank */
	void (*master)(uint32_t offset, uint32_t value);                /* a register of the bus's master */
	uint32_t (*master_read)(uint32_t offset);
	void (*wait_us)(uint32_t us);
};

/* the codec */
#define MICC_TX_CH1             0x300e
#define MICC_TX_CH2             0x300f
#define MICC_TX_CH3             0x3010
#define MICC_TX_CH3_HPF         0x3011
#define MICC_MICB3              0x3025
#define MICC_MICB1_TEST_2       0x306c
#define MICC_MICB2_TEST_2       0x306f
#define MICC_MICB3_TEST_2       0x3072
#define MICC_CH2_SEL            0x3127  /* bit 7, ADC2's input: 0 AMIC2 (the plug's), 1 AMIC3 */
#define MICC_ANA_CLK            0x3408
#define MICC_DIG_CLK            0x3409
#define MICC_REQ                0x3457
#define MICC_GAIN               12      /* "ADC2 Volume", 0 to 20 */

/* the TX macro: decimator 0 */
#define MICM_MUX0_CFG0          0x100
#define MICM_MUX0_CFG1          0x104
#define MICM_CTL                0x400
#define MICM_CFG0               0x404
#define MICM_VOLUME             0x40c
#define MICM_SEC2               0x418
#define MICM_SEC7               0x42c
#define MICM_CTL_MUTE           0x10u
#define MICM_CTL_CLOCK          0x20u
#define MICM_HPF                0x60u
#define MICM_HPF_150HZ          (2u << 5)

/* the bus: the codec's data port 1 and the master's port 3, channel 1; { interval 3, offsets 2 and 0, lane 0 } */
#define MICS_CODEC_PORT         0x100u  /* + 0x120.. + 0x10 for bank 1 */
#define MICS_MASTER_PORT        0x200u  /* + 0x1124.. + 0x40 for bank 1 */
#define MICS_INTERVAL           3
#define MICS_OFFSET1            2
#define MICS_OFFSET2            0
#define MICS_LANE               0
#define MICS_FRAME              0x101cu /* + 0x40 for bank 1 */
#define MICS_STATUS             0x104cu /* bit 0: the bank in use */
#define MICS_FRAME_MASK         0xff00ffu

#define MIC_UNMUTE_MS           40      /* TX_MACRO_TX_UNMUTE_DELAY_MS */
#define MIC_SETTLED_MS          300

struct wcd937x_mic {
	const struct wcd937x_mic_ops *ops;
	bool decimator, analog, ports, unmuted, settled;
	uint32_t cut_off;               /* the decimator's high-pass filter as it was found */
};

/* swrm_copy_data_port_config(), swrm_disable_ports() */
static inline void
wcd937x_mic_ports(const struct wcd937x_mic_ops *o, uint32_t bank, bool on)
{
	const uint16_t codec = (uint16_t)(MICS_CODEC_PORT + 0x10 * bank);
	const uint32_t master = MICS_MASTER_PORT + 0x40 * bank;

	o->port((uint16_t)(codec + 0x120), on ? 1 : 0);
	if (on) {
		o->port((uint16_t)(codec + 0x122), MICS_INTERVAL);
		o->port((uint16_t)(codec + 0x124), MICS_OFFSET1);
		o->port((uint16_t)(codec + 0x125), MICS_OFFSET2);
		o->port((uint16_t)(codec + 0x128), MICS_LANE);
	}
	o->master(master + 0x1124, (on ? 1u << 24 : 0) | MICS_OFFSET2 << 16 | MICS_OFFSET1 << 8 | MICS_INTERVAL);
	if (on) {
		o->master(master + 0x1128, MICS_LANE);
		o->master(master + 0x1134, 0xf0);
	}
}

/* swrm_slvdev_datapath_control(): the ports into the bank not in use, its frame, the change to it, the ports into the other */
static inline bool
wcd937x_mic_bus(const struct wcd937x_mic_ops *o, bool on)
{
	const uint32_t bank = o->master_read(MICS_STATUS) & 1 ? 0 : 1, columns = on ? 7 : 0;    /* 16 of them, or 2 */
	const uint32_t period = 9600000u * 2 / (50 * (on ? 16 : 2) * 4000);
	const uint32_t frame = 1u << 3 | columns | (period - 1) << 16;                          /* (1 << 3: 50 rows) */
	bool changed = false;

	if (on) {
		o->every((uint16_t)(0xe0 + 0x10 * bank), 1);
	}
	wcd937x_mic_ports(o, bank, on);
	o->master(MICS_FRAME + 0x40 * bank, (o->master_read(MICS_FRAME + 0x40 * bank) & ~MICS_FRAME_MASK) | frame);
	o->change_bank((uint16_t)(0x60 + 0x10 * bank), (uint8_t)(1u << 3 | columns));
	for (int i = 0; i < 10 && !changed; i++) {
		o->wait_us(1000);
		changed = (o->master_read(MICS_STATUS) & 1) == bank;
	}
	if (changed || !on) {
		wcd937x_mic_ports(o, bank ? 0 : 1, on);
	}
	return changed;
}

static inline bool
wcd937x_mic_decimator_on(struct wcd937x_mic *m)
{
	const struct wcd937x_mic_ops *o = m->ops;

	m->decimator = true;
	m->cut_off = o->macro_read(MICM_CFG0) & MICM_HPF;
	if (!o->macro(MICM_SEC7, 0x3f, 0x0e) ||                 /* tx_macro_init() */
	    !o->macro(MICM_CFG0, 0x80, 0x00) ||                 /* an analog microphone, not a digital one */
	    !o->macro(MICM_MUX0_CFG0, 0x0f, 3) ||               /* "TX SMIC MUX0": ADC2 */
	    !o->macro(MICM_MUX0_CFG1, 0x03, 1) ||               /* "TX DEC0 MUX": SWR_MIC */
	    !o->macro(MICM_CTL, 0x0f, 4) ||                     /* 48 kHz */
	    !o->macro(MICM_CTL, MICM_CTL_MUTE, MICM_CTL_MUTE) || !o->macro(MICM_CTL, MICM_CTL_CLOCK, MICM_CTL_CLOCK) ||
	    !o->macro(MICM_SEC2, 0x01, 0x00)) {
		return false;
	}
	if (m->cut_off != MICM_HPF_150HZ) {                     /* 150 Hz while it settles */
		if (!o->macro(MICM_CFG0, MICM_HPF, MICM_HPF_150HZ) || !o->macro(MICM_SEC2, 0x02, 0x02)) {
			return false;
		}
		o->wait_us(1000);
		if (!o->macro(MICM_SEC2, 0x02, 0x00)) {
			return false;
		}
	}
	return o->macro(MICM_VOLUME, 0xff, 0);                  /* "TX_DEC0 Volume" 84: 0 dB; after the clock, as Android */
}

static inline bool
wcd937x_mic_analog_on(struct wcd937x_mic *m)
{
	const struct wcd937x_mic_ops *o = m->ops;

	m->analog = true;
	return o->codec(MICC_CH2_SEL, 0x80, 0x80) && o->codec(MICC_TX_CH2, 0x1f, MICC_GAIN) &&
	       /* "MIC BIAS3" */
	       o->codec(MICC_DIG_CLK, 0xe0, 0xe0) && o->codec(MICC_ANA_CLK, 0x10, 0x10) &&
	       o->codec(MICC_MICB1_TEST_2, 0x01, 0x01) && o->codec(MICC_MICB2_TEST_2, 0x01, 0x01) &&
	       o->codec(MICC_MICB3_TEST_2, 0x01, 0x01) && o->codec(MICC_MICB3, 0xc0, 0x40) &&
	       /* "ADC2" */
	       o->codec(MICC_DIG_CLK, 0x80, 0x80) && o->codec(MICC_ANA_CLK, 0x08, 0x08) && o->codec(MICC_ANA_CLK, 0x10, 0x10) &&
	       /* "ADC2 REQ" (it asks for all three converters) */
	       o->codec(MICC_REQ, 0x02, 0x02) && o->codec(MICC_REQ, 0x01, 0x00) && o->codec(MICC_TX_CH2, 0x40, 0x40) &&
	       o->codec(MICC_TX_CH3_HPF, 0x40, 0x40) && o->codec(MICC_DIG_CLK, 0x70, 0x70) && o->codec(MICC_TX_CH1, 0x80, 0x80) &&
	       o->codec(MICC_TX_CH2, 0x40, 0x00) && o->codec(MICC_TX_CH2, 0x80, 0x80) && o->codec(MICC_TX_CH3, 0x80, 0x80);
}

/* what must be so for a sound to come: not every register reads back as written, these have to */
static inline bool
wcd937x_mic_check(const struct wcd937x_mic *m)
{
	const struct wcd937x_mic_ops *o = m->ops;
	uint8_t supply = 0, channel = 0, input = 0;

	return o->codec_read(MICC_MICB3, &supply) && o->codec_read(MICC_TX_CH2, &channel) && o->codec_read(MICC_CH2_SEL, &input) &&
	       (supply & 0xc0) == 0x40 && (channel & 0x80) != 0 && (input & 0x80) != 0 &&
	       (o->macro_read(MICM_CTL) & 0x2f) == (MICM_CTL_CLOCK | 4) && (o->macro_read(MICM_MUX0_CFG0) & 0x0f) == 3 &&
	       (o->macro_read(MICM_MUX0_CFG1) & 0x03) == 1;
}

/* back, as far as it was done; everything is tried, whatever fails */
static inline void
wcd937x_mic_off(struct wcd937x_mic *m)
{
	const struct wcd937x_mic_ops *o = m->ops;

	if (m->decimator) {
		(void)o->macro(MICM_CTL, MICM_CTL_MUTE, MICM_CTL_MUTE);
	}
	if (m->analog) {
		(void)o->codec(MICC_TX_CH1, 0x80, 0x00);
		(void)o->codec(MICC_TX_CH2, 0x80, 0x00);
		(void)o->codec(MICC_TX_CH3, 0x80, 0x00);
	}
	if (m->ports) {
		(void)wcd937x_mic_bus(o, false);
		m->ports = false;
	}
	if (m->analog) {
		(void)o->codec(MICC_MICB3, 0xc0, 0x00);
		(void)o->codec(MICC_DIG_CLK, 0x90, 0x00);
		(void)o->codec(MICC_ANA_CLK, 0x18, 0x00);
		(void)o->codec(MICC_CH2_SEL, 0x80, 0x00);
		m->analog = false;
	}
	if (m->decimator) {
		(void)o->macro(MICM_CTL, MICM_CTL_CLOCK, 0);
		(void)o->macro(MICM_CTL, MICM_CTL_MUTE, 0);
		(void)o->macro(MICM_CFG0, MICM_HPF, m->cut_off);
		(void)o->macro(MICM_MUX0_CFG1, 0x03, 0);
		(void)o->macro(MICM_MUX0_CFG0, 0x0f, 0);
		m->decimator = false;
	}
	m->unmuted = m->settled = false;
}

/* The codec set up (its registers' start values, its supplies' voltages) and the bus awake: the microphone on, still muted. */
static inline bool
wcd937x_mic_on(struct wcd937x_mic *m, const struct wcd937x_mic_ops *ops)
{
	*m = (struct wcd937x_mic){ .ops = ops };
	if (wcd937x_mic_decimator_on(m) && wcd937x_mic_analog_on(m)) {
		m->ports = true;
		if (wcd937x_mic_bus(ops, true) && wcd937x_mic_check(m)) {
			return true;
		}
	}
	wcd937x_mic_off(m);
	return false;
}

/* `ms' since it was switched on: heard after 40, its filter back to what it was after 300. False when a step was not taken. */
static inline bool
wcd937x_mic_tick(struct wcd937x_mic *m, uint32_t ms)
{
	const struct wcd937x_mic_ops *o = m->ops;

	if (!m->unmuted && ms >= MIC_UNMUTE_MS) {
		m->unmuted = o->macro(MICM_CTL, MICM_CTL_MUTE, 0);
		if (!m->unmuted) {
			return false;
		}
	}
	if (!m->settled && ms >= MIC_SETTLED_MS) {
		m->settled = true;
		if (m->cut_off != MICM_HPF_150HZ) {
			if (!o->codec(MICC_TX_CH2, 0x20, 0x00) || !o->macro(MICM_CFG0, MICM_HPF, m->cut_off) ||
			    !o->macro(MICM_SEC2, 0x03, 0x02)) {
				return false;
			}
			o->wait_us(1000);
			return o->macro(MICM_SEC2, 0x03, 0x01);
		}
	}
	return true;
}

/* ---- the plug's voltages ---- */

/* a microphone supply's register value: 1000 to 2850 mV in steps of 50 (wcd937x_get_micb_vout_ctl_val()); -1: not one */
static inline int
wcd937x_bias_value(uint32_t millivolts)
{
	return millivolts >= 1000 && millivolts <= 2850 && millivolts % 50 == 0 ? (int)((millivolts - 1000) / 50) : -1;
}

/* the plug detector's converter, in mV: 12.5 mV a step at a supply of 1.8 V (wcd_get_voltage_from_adc()) */
static inline int
wcd937x_plug_mv(uint8_t adc, uint32_t supply_mv)
{
	return (int)((uint32_t)adc * 125u * supply_mv / 18000u);
}

#endif
