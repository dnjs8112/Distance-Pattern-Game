#include <linux/init.h>
#include <linux/module.h>
#include <linux/types.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/errno.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/ioport.h>
#include <asm/io.h>
#include <linux/interrupt.h>
#include <linux/gpio.h>
#include <linux/sched.h>
#include <linux/wait.h>
#include <linux/atomic.h>

#include "my_ioctl.h"

#define MAX_BUF 26

static unsigned int device_major = 120;
static unsigned int device_minor_start = 0;
static unsigned int device_minor_count = 4;
static dev_t devt;
static struct cdev *my_cdev;

static char rbuf[MAX_BUF];
static char wbuf[MAX_BUF];

#define RP1_PERI_BASE		0x1f00000000UL
#define LED_RED_GPIO     17
#define LED_YELLOW_GPIO  22
#define LED_GREEN_GPIO   23

/* IO_BANK0 */
#define IO_PHY_BASE		(RP1_PERI_BASE + 0xd0000)
#define IO_PHY_SIZE		0x100
#define IO_GPIOn_CTRL(n)	(0x004 + (n) * 8)

/* SYS_RIO0 */
#define RIO_PHY_BASE		(RP1_PERI_BASE + 0xe0000)
#define RIO_PHY_SIZE		0x4000
#define RIO_SET_OUT		0x2000
#define RIO_SET_OE		0x2004
#define RIO_CLR_OUT		0x3000
#define RIO_CLR_OE		0x3004

/* PADS_BANK0 */
#define PADS_PHY_BASE		(RP1_PERI_BASE + 0xf0000)
#define PADS_PHY_SIZE		0x100
#define PADS_GPIOn(n)		(0x04 + (n) * 4)

#define CONF_REQUEST_MEM_REGION_EN 0

static volatile unsigned long io_base;
static volatile unsigned long rio_base;
static volatile unsigned long pads_base;
#if CONF_REQUEST_MEM_REGION_EN
static struct resource *io_mem;
static struct resource *rio_mem;
static struct resource *pads_mem;
#endif

#define GPIO_BASE 569
#define GPIO_KEY 16
int irq_key;
static int irq_enabled = 0;

#define KEY_MINOR 3
static DECLARE_WAIT_QUEUE_HEAD(my_waitqueue);
static atomic_t my_flag = ATOMIC_INIT(0);

#include <linux/platform_device.h>
#define DEVICE_NAME "my_pdev"

struct my_platform_config {
	int led_status;
};

#define CONF_DT 1

#if CONF_DT
#include <linux/version.h>
#include <linux/mod_devicetable.h>
#include <linux/property.h>
#endif

static resource_size_t io_phy_base;
static resource_size_t io_phy_size;
static resource_size_t rio_phy_base;
static resource_size_t rio_phy_size;
static resource_size_t pads_phy_base;
static resource_size_t pads_phy_size;
static int irq;
#if CONF_DT
#else
static int irq_flags;
#endif 
static const unsigned int led_gpio[] = {
    LED_RED_GPIO,
    LED_YELLOW_GPIO,
    LED_GREEN_GPIO
};
static int led_status;

static void led_init(int gpio)
{
    iowrite32((0x1 << gpio), (void *)(rio_base + RIO_CLR_OUT));
    iowrite32((0x1 << gpio), (void *)(rio_base + RIO_SET_OE));

    iowrite32((ioread32((void *)(io_base + IO_GPIOn_CTRL(gpio)))
        & ~((0xf << 12) | (0x1f << 0))) | (0x5 << 0),
        (void *)(io_base + IO_GPIOn_CTRL(gpio)));

    iowrite32((ioread32((void *)(pads_base + PADS_GPIOn(gpio)))
        & ~(0x1 << 7)) | (0x1 << 6),
        (void *)(pads_base + PADS_GPIOn(gpio)));
}

static void led_on(int gpio)
{
    iowrite32((0x1 << gpio),
              (void *)(rio_base + RIO_SET_OUT));
}

static void led_off(int gpio)
{
    iowrite32((0x1 << gpio),
              (void *)(rio_base + RIO_CLR_OUT));
}

static void key_interrupt_init(void)
{
	iowrite32((ioread32((void *)(pads_base + PADS_GPIOn(GPIO_KEY))) & ~(0x3 << 2)) | (0x1 << 6), (void *)(pads_base + PADS_GPIOn(GPIO_KEY)));
}

static long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	int ret = 0, data;
	unsigned int minor = iminor(filp->f_path.dentry->d_inode);

	printk("devtest: device_ioctl (minor = %d)\n", iminor(filp->f_path.dentry->d_inode));
	switch(cmd) {
		case MY_IOCTL_CMD_ONE:
			printk("devtest: MY_IOCTL_CMD_ONE\n");
			break;
		case MY_IOCTL_CMD_TWO:
			if(copy_from_user(&data, (int *)arg, sizeof(int))) {
				return -EFAULT;
			}
			printk("devtest: MY_IOCTL_CMD_TWO(%d)\n", data);
			ret = 2;
			break;
		case MY_IOCTL_CMD_LED_ON:
    		printk("devtest: MY_IOCTL_CMD_LED_ON\n");

    		if (minor >= ARRAY_SIZE(led_gpio)){
        		return -EINVAL;
			}
    		led_on(led_gpio[minor]);
    		break;

		case MY_IOCTL_CMD_LED_OFF:
    		printk("devtest: MY_IOCTL_CMD_LED_OFF\n");

    		if (minor >= ARRAY_SIZE(led_gpio)){
       			return -EINVAL;
			}

    		led_off(led_gpio[minor]);
   			break;
		case MY_IOCTL_CMD_IRQ_EN:
			printk("devtest: MY_IOCTL_CMD_IRQ_EN\n");
			if(!irq_enabled) {
				enable_irq(irq_key);
				irq_enabled = 1;
			}

			break;
		case MY_IOCTL_CMD_IRQ_DIS:
			printk("devtest: MY_IOCTL_CMD_IRQ_DIS\n");
			if(irq_enabled) {
				disable_irq(irq_key);
				irq_enabled = 0;
			}

			break;
		default:
			printk("devtest: unknown command\n");
			ret = -EINVAL;
			break;
	}

	return ret;
}

static ssize_t device_read(struct file *filp, char __user *buf, size_t count, loff_t *f_pos)
{
	ssize_t rlen; 
	int ret;
    char key = 'K';
	unsigned int minor = iminor(filp->f_path.dentry->d_inode);
	printk("devtest: device_read (minor = %d)\n",minor);

	if (minor == KEY_MINOR) {

        if (count == 0)
            return 0;

        /* KEY 이벤트가 없으면 대기 */
        while (atomic_xchg(&my_flag, 0) == 0) {

            /* Non-blocking I/O */
            if (filp->f_flags & O_NONBLOCK)
                return -EAGAIN;

            printk("devtest: waiting key event\n");

            /* Blocking I/O */
            ret = wait_event_interruptible(
                my_waitqueue,
                atomic_read(&my_flag) != 0
            );

            if (ret)
                return ret;
        }

        printk("devtest: key event received!\n");

        if (copy_to_user(buf, &key, 1)){
            return -EFAULT;
		}
        return 1;
    }
	
	rlen = MAX_BUF;
	if(rlen > count) {
		rlen = count;
	}
	if(copy_to_user(buf, rbuf, rlen)) {
		return -EFAULT;
	}
	printk("devtest: read %ld bytes\n", rlen);

	return rlen;
}

static ssize_t device_write(struct file *filp, const char __user *buf, size_t count, loff_t *f_pos)
{
	ssize_t wlen;

	printk("devtest: device_write (minor = %d)\n", iminor(filp->f_path.dentry->d_inode));
	wlen = MAX_BUF;
	if(wlen > count) {
		wlen = count;
	}
	if(copy_from_user(wbuf, buf, wlen)) {
		return -EFAULT;
	}
	printk("devtest: wrote %ld bytes\n", wlen);

	return wlen;
}

static int device_open(struct inode *inode, struct file *filp)
{
	printk("devtest: device_open (minor = %d)\n", iminor(inode));
	return 0;
}

static int device_release(struct inode *inode, struct file *filp)
{
	printk("devtest: device_release\n");
	return 0;
}


static const struct file_operations my_fops = {
	.owner = THIS_MODULE,
	.open = device_open,
	.release = device_release,
	.read = device_read,
	.write = device_write,
	.unlocked_ioctl = device_ioctl,
};

irqreturn_t key_isr(int irq, void *dev_id)
{
	static int count;

	printk("devtest: %s(): count = %d\n", __FUNCTION__, ++count);
	atomic_set(&my_flag, 1);
	wake_up_interruptible(&my_waitqueue);
	return IRQ_HANDLED;
}

#if CONF_DT
static const struct of_device_id my_pdev_of_match[] = {
	{ .compatible = "my-pdev", },
	{ },
};
MODULE_DEVICE_TABLE(of, my_pdev_of_match);
#endif

static int driver_probe(struct platform_device *pdev)
{
	int ret, i;
	struct resource *res;
#if CONF_DT
#else
	struct my_platform_config *config = pdev->dev.platform_data;
#endif

	printk("devtest: device_init\n");

	devt = MKDEV(device_major, device_minor_start);
	ret = register_chrdev_region(devt, device_minor_count, "my_device");
	if(ret < 0) {
		printk("devtest: can't get major %d\n", device_major);
		goto err0;
	}

	my_cdev = cdev_alloc();
	my_cdev->ops = &my_fops;
	my_cdev->owner = THIS_MODULE;
	ret = cdev_add(my_cdev, devt, device_minor_count);
	if(ret) {
		printk("devtest: can't add device %d\n", devt);
		goto err1;
	}

	/* init buffers */
	for(i=0; i<MAX_BUF; i++) rbuf[i] = 'A' + i;
	for(i=0; i<MAX_BUF; i++) wbuf[i] = 0;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res) {
		printk("devtest: can't allocate resource\n");
		ret = -ENODEV;
		goto err9;
	}
	io_phy_base = res->start;
	io_phy_size = res->end - res->start;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (!res) {
		printk("devtest: can't allocate resource\n");
		ret = -ENODEV;
		goto err9;
	}
	rio_phy_base = res->start;
	rio_phy_size = res->end - res->start;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 2);
	if (!res) {
		printk("devtest: can't allocate resource\n");
		ret = -ENODEV;
		goto err9;
	}
	pads_phy_base = res->start;
	pads_phy_size = res->end - res->start;

#if CONF_DT
	irq = platform_get_irq(pdev, 0);
	if (irq <= 0) {
		printk("devtest: can't find IRQ\n");
		ret = -ENODEV;
		goto err9;
	}
#else
	res = platform_get_resource(pdev, IORESOURCE_IRQ, 0);
	if (!res) {
		printk("devtest: can't allocate resource\n");
		ret = -ENODEV;
		goto err9;
	}
	irq = res->start;
	irq_flags = res->flags & IRQF_TRIGGER_MASK;
#endif

#if CONF_DT
	{
		struct device *dev = &pdev->dev;

		if(device_property_read_u32(dev, "led_status", &led_status)) {
			goto err1;
		}
	}
#else
	led_status = config->led_status;
#endif

#if CONF_REQUEST_MEM_REGION_EN
	io_mem = request_mem_region(io_phy_base, io_phy_size, "io");
	if (io_mem == NULL) {
		printk("devtest: failed to get memory region\n");
		ret = -EIO;
		goto err2;
	}

	rio_mem = request_mem_region(rio_phy_base, rio_phy_size, "rio");
	if (rio_mem == NULL) {
		printk("devtest: failed to get memory region\n");
		ret = -EIO;
		goto err3;
	}

	pads_mem = request_mem_region(pads_phy_base, pads_phy_size, "pads");
	if (pads_mem == NULL) {
		printk("devtest: failed to get memory region\n");
		ret = -EIO;
		goto err4;
	}
#endif

	io_base = (unsigned long)ioremap(io_phy_base, io_phy_size);
	if (io_base == 0) {
		printk("devtest: ioremap error\n");
		ret = -EIO;
		goto err5;
	}

	rio_base = (unsigned long)ioremap(rio_phy_base, rio_phy_size);
	if (rio_base == 0) {
		printk("devtest: ioremap error\n");
		ret = -EIO;
		goto err6;
	}

	pads_base = (unsigned long)ioremap(pads_phy_base, pads_phy_size);
	if (pads_base == 0) {
		printk("devtest: ioremap error\n");
		ret = -EIO;
		goto err7;
	}

	for (i = 0; i < ARRAY_SIZE(led_gpio); i++) {
    led_init(led_gpio[i]);

    if (led_status == 0)
        led_off(led_gpio[i]);
    else
        led_on(led_gpio[i]);
}

#if CONF_DT
	key_interrupt_init();
	irq_key = irq;
	if(request_irq(irq_key, key_isr, 0, "key_int", NULL)) {
		printk("devtest: IRQ %d is not free\n", irq_key);
		ret = -EIO;
		goto err8;
	}
#else
	key_interrupt_init();
	irq_key = gpio_to_irq(GPIO_BASE + irq);
	if(request_irq(irq_key, key_isr, irq_flags, "key_int", NULL)) {
		printk("devtest: IRQ %d is not free\n", irq_key);
		ret = -EIO;
		goto err8;
	}
#endif
	printk("devtest: IRQ %d is enabled\n", irq_key);
	irq_enabled = 1;

	return 0;
err8:
	iounmap((void *)pads_base);
err7:
	iounmap((void *)rio_base);
err6:
	iounmap((void *)io_base);
err5:

#if CONF_REQUEST_MEM_REGION_EN
	release_mem_region(pads_phy_base, pads_phy_size);
err4:
	release_mem_region(rio_phy_base, rio_phy_size);
err3:
	release_mem_region(io_phy_base, io_phy_size);
err2:
#endif

err9:
	cdev_del(my_cdev);
err1:
	unregister_chrdev_region(devt, device_minor_count);
err0:
	return ret;
}

static int driver_remove(struct platform_device *pdev)
{
	printk("devtest: device_exit\n");

	free_irq(irq_key, NULL); 
	irq_enabled = 0;

	led_off(LED_RED_GPIO);
	led_off(LED_YELLOW_GPIO);
	led_off(LED_GREEN_GPIO);

	iounmap((void *)pads_base);
	iounmap((void *)rio_base);
	iounmap((void *)io_base);

#if CONF_REQUEST_MEM_REGION_EN
	release_mem_region(pads_phy_base, pads_phy_size);
	release_mem_region(rio_phy_base, rio_phy_size);
	release_mem_region(io_phy_base, io_phy_size);
#endif

	cdev_del(my_cdev);
	unregister_chrdev_region(devt, device_minor_count);

	return 0;
}

#if CONF_DT
#else
static void my_release_device(struct device *dev)
{
	printk("devtest: my_release_device\n");
};

static struct resource my_resources[] = {
	[0] = {
		.start  = IO_PHY_BASE,
		.end    = IO_PHY_BASE + IO_PHY_SIZE,
		.flags  = IORESOURCE_MEM,
	},
	[1] = {
		.start  = RIO_PHY_BASE,
		.end    = RIO_PHY_BASE + RIO_PHY_SIZE,
		.flags  = IORESOURCE_MEM,
	},
	[2] = {
		.start  = PADS_PHY_BASE,
		.end    = PADS_PHY_BASE + PADS_PHY_SIZE,
		.flags  = IORESOURCE_MEM,
	},
	[3] = {
		.start  = GPIO_KEY,
		.end    = GPIO_KEY,
		.flags  = IORESOURCE_IRQ | IRQF_TRIGGER_FALLING,
	},
};

static struct my_platform_config my_config = {
	.led_status = 0,
};

struct platform_device my_platform_device = {
	.name           = DEVICE_NAME,
	.id             = 0,
	.num_resources  = ARRAY_SIZE(my_resources),
	.resource       = my_resources,
	.dev    = {
		.platform_data  = &my_config,
		.release        = my_release_device,
	},
};
#endif

static int driver_suspend(struct platform_device *pdev, pm_message_t pm)
{
	return 0;
}

static int driver_resume(struct platform_device *pdev)
{
	return 0;
}

static struct platform_driver my_platform_driver = {
	.probe          = driver_probe,
	.remove         = driver_remove,
	.suspend        = driver_suspend,
	.resume         = driver_resume,
	.driver         = {
		.name   = DEVICE_NAME,
		.owner  = THIS_MODULE,
#if CONF_DT
		.of_match_table = my_pdev_of_match,
#endif
	},
};

static int __init platform_device_init(void)
{
	int ret;

	printk("devtest: platform_device_init\n");

#if CONF_DT
	ret = platform_driver_register(&my_platform_driver);
	if(ret) {
		printk("platform_driver_register failed (ret=%d)\n", ret);
	}
#else
	ret = platform_device_register(&my_platform_device);
	if(ret) {
		printk("platform_device_register failed (ret=%d)\n", ret);
		return ret;
	}

	ret = platform_driver_register(&my_platform_driver);
	if(ret) {
		platform_device_unregister(&my_platform_device);
		printk("platform_driver_register failed (ret=%d)\n", ret);
	}
#endif

	return ret;
}

static void __exit platform_device_exit(void)
{
	printk("devtest: platform_device_exit\n");

	platform_driver_unregister(&my_platform_driver);
#if CONF_DT
#else
	platform_device_unregister(&my_platform_device);
#endif
}

module_init(platform_device_init);
module_exit(platform_device_exit);

MODULE_LICENSE("GPL");
