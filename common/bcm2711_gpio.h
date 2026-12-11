/* SPDX-License-Identifier: GPL-2.0 */
#ifndef ELEVATOR_BCM2711_GPIO_H
#define ELEVATOR_BCM2711_GPIO_H

#include <linux/bitops.h>
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/printk.h>
#include <linux/types.h>

/* BCM2711 ARM Peripherals, section 5. Only GPIO bank 0 is used. */
#define BCM2711_GPFSEL0 0x00
#define BCM2711_GPSET0  0x1c
#define BCM2711_GPCLR0  0x28
#define BCM2711_GPLEV0  0x34
#define BCM2711_PUPPDN0 0xe4
#define BCM2711_BANK0_SIZE (BCM2711_PUPPDN0 + 2 * sizeof(u32))

#define BCM2711_FSEL_IN  0U
#define BCM2711_FSEL_OUT 1U
#define BCM2711_PULL_UP  1U

struct bcm2711_gpio {
    void __iomem *base;
    u32 mask;
    bool output;
    u32 saved_pull[2];
};

static inline void bcm2711_gpio_write(const struct bcm2711_gpio *gpio,
                                      unsigned int pin, bool high)
{
    writel(BIT(pin), gpio->base + (high ? BCM2711_GPSET0 : BCM2711_GPCLR0));
}

static inline u32 bcm2711_gpio_levels(const struct bcm2711_gpio *gpio)
{
    return readl(gpio->base + BCM2711_GPLEV0);
}

static inline void bcm2711_gpio_update(const struct bcm2711_gpio *gpio,
                                       unsigned int offset, u32 mask, u32 bits)
{
    u32 previous = readl(gpio->base + offset);

    writel((previous & ~mask) | bits, gpio->base + offset);
}

static inline int bcm2711_gpio_map(struct bcm2711_gpio *gpio)
{
    struct device_node *node;
    struct resource res;
    int ret;

    if (!of_machine_is_compatible("brcm,bcm2711"))
        return -ENODEV;

    node = of_find_compatible_node(NULL, NULL, "brcm,bcm2711-gpio");
    if (!node)
        return -ENODEV;
    ret = of_device_is_available(node) ? of_address_to_resource(node, 0, &res) : -ENODEV;
    of_node_put(node);
    if (ret)
        return ret;
    /* Pi 4 DTs can inherit the BCM2835 node's 0xb4 length. BCM2711's
     * pull registers are still present at 0xe4/0xe8 in the same page.
     */
    if (resource_size(&res) < BCM2711_BANK0_SIZE && resource_size(&res) != 0xb4)
        return -EINVAL;

    gpio->base = ioremap(res.start, BCM2711_BANK0_SIZE);
    return gpio->base ? 0 : -ENOMEM;
}

/* Load/unload these modules serially: GPFSEL and pull registers are shared. */
static inline int bcm2711_gpio_setup(struct bcm2711_gpio *gpio, u32 mask, bool output)
{
    unsigned int pin;
    int ret;

    ret = bcm2711_gpio_map(gpio);
    if (ret)
        return ret;

    for (pin = 0; pin < 32; pin++) {
        u32 fsel;

        if (!(mask & BIT(pin)))
            continue;
        fsel = readl(gpio->base + BCM2711_GPFSEL0 + 4 * (pin / 10));
        if (((fsel >> (3 * (pin % 10))) & 7U) != BCM2711_FSEL_IN) {
            pr_err("elevator GPIO%u is not in input mode; refusing to reconfigure it\n", pin);
            iounmap(gpio->base);
            gpio->base = NULL;
            return -EBUSY;
        }
    }

    gpio->mask = mask;
    gpio->output = output;
    if (output) {
        /* Load LOW before switching the pins to output to avoid a high pulse. */
        writel(mask, gpio->base + BCM2711_GPCLR0);
    } else {
        gpio->saved_pull[0] = readl(gpio->base + BCM2711_PUPPDN0);
        gpio->saved_pull[1] = readl(gpio->base + BCM2711_PUPPDN0 + 4);
    }

    for (pin = 0; pin < 32; pin++) {
        unsigned int shift;

        if (!(mask & BIT(pin)))
            continue;
        if (output) {
            shift = 3 * (pin % 10);
            bcm2711_gpio_update(gpio, BCM2711_GPFSEL0 + 4 * (pin / 10),
                                7U << shift, BCM2711_FSEL_OUT << shift);
        } else {
            shift = 2 * (pin % 16);
            bcm2711_gpio_update(gpio, BCM2711_PUPPDN0 + 4 * (pin / 16),
                                3U << shift, BCM2711_PULL_UP << shift);
        }
    }
    return 0;
}

static inline void bcm2711_gpio_release(struct bcm2711_gpio *gpio)
{
    unsigned int pin;

    if (gpio->output)
        writel(gpio->mask, gpio->base + BCM2711_GPCLR0);
    for (pin = 0; pin < 32; pin++) {
        unsigned int shift;
        u32 mask;

        if (!(gpio->mask & BIT(pin)))
            continue;
        if (gpio->output) {
            shift = 3 * (pin % 10);
            bcm2711_gpio_update(gpio, BCM2711_GPFSEL0 + 4 * (pin / 10),
                                7U << shift, BCM2711_FSEL_IN);
        } else {
            shift = 2 * (pin % 16);
            mask = 3U << shift;
            bcm2711_gpio_update(gpio, BCM2711_PUPPDN0 + 4 * (pin / 16),
                                mask, gpio->saved_pull[pin / 16] & mask);
        }
    }
    iounmap(gpio->base);
    gpio->base = NULL;
}

#endif
