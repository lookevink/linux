// SPDX-License-Identifier: GPL-2.0-only OR MIT
/*
 * J516S's Mesa (Touch ID sensor) power and sleep, as macOS 27.2 keeps them through a system
 * sleep. macOS has the sensor's rail on (the ADT's spi2/mesa function-mesa_pwr: nub-gpio 33;
 * measured high on macOS, low on Linux) and, at its power-state 0, sends the sleep command
 * 80 31 00 07 00 00 00 (transmit only) and keeps the rail on: AppleMesa's disableSensorGated
 * cuts power only for a user override. Linux's SEP driver runs J516S sleep-only and never brings
 * the sensor up. Nothing else of the sensor is driven here: no patch, no capture.
 */
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/gpio/consumer.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/pm.h>
#include <linux/spi/spi.h>
#include <linux/string.h>

/* The ADT's power-off-delay and power-on-delay */
#define MESA_OFF_MS		10
#define MESA_ON_MS		7
#define MESA_STATUS_LEN		16

static const u8 mesa_sleep_cmd[] = { 0x80, 0x31, 0x00, 0x07, 0x00, 0x00, 0x00 };

struct j516s_mesa {
	struct gpio_desc *rail;
};

static int j516s_mesa_status(struct spi_device *spi, u8 *buf)
{
	memset(buf, 0, MESA_STATUS_LEN);
	return spi_read(spi, buf, MESA_STATUS_LEN);
}

static int j516s_mesa_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct j516s_mesa *m;
	u8 status[MESA_STATUS_LEN];
	int ret;

	m = devm_kzalloc(dev, sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	spi->bits_per_word = 8;
	ret = spi_setup(spi);
	if (ret)
		return dev_err_probe(dev, ret, "Mesa: SPI setup\n");
	/* As macOS's power cycle: driven off first, then on */
	m->rail = devm_gpiod_get(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(m->rail))
		return dev_err_probe(dev, PTR_ERR(m->rail), "Mesa: rail GPIO\n");
	msleep(MESA_OFF_MS);
	gpiod_set_value_cansleep(m->rail, 1);
	msleep(MESA_ON_MS);
	ret = j516s_mesa_status(spi, status);
	spi_set_drvdata(spi, m);
	dev_info(dev, "Mesa: rail on, mode %u, %u Hz; status read %d: %*phN\n",
		 (unsigned int)(spi->mode & (SPI_CPOL | SPI_CPHA)), spi->max_speed_hz, ret,
		 MESA_STATUS_LEN, status);
	return 0;
}

static int j516s_mesa_suspend(struct device *dev)
{
	struct spi_device *spi = to_spi_device(dev);
	struct j516s_mesa *m = spi_get_drvdata(spi);
	int ret;

	/* macOS's sleep command, transmit only; the rail stays on */
	ret = spi_write(spi, mesa_sleep_cmd, sizeof(mesa_sleep_cmd));
	dev_info(dev, "Mesa: sleep command %*phN sent (%d), rail %d\n",
		 (int)sizeof(mesa_sleep_cmd), mesa_sleep_cmd, ret,
		 gpiod_get_value_cansleep(m->rail));
	return 0;
}

static int j516s_mesa_resume(struct device *dev)
{
	struct spi_device *spi = to_spi_device(dev);
	u8 status[MESA_STATUS_LEN];
	int ret = j516s_mesa_status(spi, status);

	/* macOS reads the sensor's status at the wake */
	dev_info(dev, "Mesa: status after the sleep %d: %*phN\n", ret, MESA_STATUS_LEN, status);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(j516s_mesa_pm, j516s_mesa_suspend, j516s_mesa_resume);

static const struct of_device_id j516s_mesa_of_match[] = {
	{ .compatible = "apple,j516s-mesa" },
	{ }
};
MODULE_DEVICE_TABLE(of, j516s_mesa_of_match);

static const struct spi_device_id j516s_mesa_ids[] = {
	{ "j516s-mesa", 0 },
	{ }
};

static struct spi_driver j516s_mesa_driver = {
	.driver = {
		.name = "j516s-mesa",
		.of_match_table = j516s_mesa_of_match,
		.pm = pm_sleep_ptr(&j516s_mesa_pm),
	},
	.id_table = j516s_mesa_ids,
	.probe = j516s_mesa_probe,
};
module_spi_driver(j516s_mesa_driver);

MODULE_DESCRIPTION("J516S Mesa rail and sleep command, as macOS");
MODULE_LICENSE("Dual MIT/GPL");
