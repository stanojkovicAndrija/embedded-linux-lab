#include <linux/module.h>
#include <linux/cdev.h> /* struct cdev */
#include <linux/i2c.h> /* struct i2c_client */
#include <linux/types.h> /* dev_t, u8 */
/*
 * A character driver is kernel code that lets programs interact with a
 * device through a file, usually under /dev. Programs use ordinary
 * operations like read() and write(), and the driver decides what those
 * operations do.
 *
 * For your TMP105, cat /dev/tmp105_0 calls your driver's read() function.
 * The driver reads the sensor over I2C and sends the temperature back as
 * text.
 */

static struct device *my_device;
struct tmp105_data {
	struct i2c_client *client; /* I2C client used to access the sensor. */
	struct cdev cdev; /* Character device for /dev/tmp105_0. */
	dev_t devt; /* Major and minor device numbers. */
	u8 config; /* Cached value of the configuration register. */
	struct class *class; /* new: so remove() can destroy it */
};
#define TMP105_REG_TEMP 0x00
#define TMP105_REG_CONF 0x01

static const uint8_t res_val[4] = { 0x00, 0x20, 0x40, 0x60 };

/*
 * Device tree match table:
 *
 * 1. tmp105_idtable lists the "compatible" strings this driver supports.
 *    If a device tree node has compatible = "ti,tmp105", the kernel knows
 *    this driver should handle it and calls tmp105_probe().
 *
 * 2. The empty {} at the end marks the end of the list. The kernel stops
 *    searching when it reaches it.
 *
 * 3. MODULE_DEVICE_TABLE(of, tmp105_idtable) copies the table into the
 *    module file (.ko). This lets udev/modprobe load the module
 *    automatically when a matching device tree node is found. "of" stands
 *    for Open Firmware, the old name for device tree.
 */
static const struct of_device_id tmp105_idtable[] = { { .compatible =
								"ti,tmp105" },
						      {} };
MODULE_DEVICE_TABLE(of, tmp105_idtable);
static int init_conf_reg(struct tmp105_data *data)
{
	int ret = 0;
	ret = i2c_smbus_read_byte_data(data->client, TMP105_REG_CONF);
	if (ret < 0) {
		return ret;
	}
	data->config = ret;
	return 0;
}
/*
 * Open steps:
 *
 * Called when a program opens /dev/tmp105_0. For example, cat opens the
 * file before it reads it.
 *
 * 1. inode->i_cdev points to data->cdev, the cdev that probe registered
 *    with cdev_add(). container_of() uses that pointer to get the address
 *    of the whole struct tmp105_data that contains it.
 *
 * 2. file->private_data saves that pointer in the open file. Later, read()
 *    and write() get the same struct from file->private_data, so they can
 *    use data->client to talk to the sensor.
 *
 * 3. Returning 0 tells the kernel that the open succeeded.
 */
static int tmp105_open(struct inode *inode, struct file *file)
{
	struct tmp105_data *my_data;
	my_data = container_of(inode->i_cdev, struct tmp105_data, cdev);
	file->private_data = my_data;
	pr_info("%s: File successfully opened\n", __func__);
	return 0;
}

static ssize_t tmp105_read(struct file *file, char *buffer, size_t length,
			   loff_t *offset)
{
	ssize_t ret;
	struct tmp105_data *data =
		file->private_data; //pointer to the pointer from open()
	ret = i2c_smbus_read_word_swapped(data->client, TMP105_REG_TEMP);
	if (ret < 0) {
		pr_err("%s: Failed to read from temperature configuration register: %d\n",
		       __func__, ret);
		return ret;
	}
	int raw_temp = (s16)ret / 16; //removes 4 bits
	int temp = raw_temp * 1000 / 16;
	char text[32];
	int text_len;
	pr_info("%s: raw=0x%04x, temperature=%d °C\n", __func__,
		(unsigned int)ret, temp / 1000);
	text_len = scnprintf(text, sizeof(text), "%d\n", temp);
	ret = simple_read_from_buffer(
		buffer, length, offset, text,
		text_len); //copies result from kernel to user space
	return ret;
}

static int tmp105_mode_shutdown(struct tmp105_data *data, bool shutdown)
{
	int ret = 1;
	if (shutdown) {
		ret = i2c_smbus_write_byte_data(data->client, TMP105_REG_CONF,
						data->config | BIT(0));
		if (ret < 0) {
			pr_err("%s: Failed to turn on shutdown mode:%d",
			       __func__, ret);
			return -EINVAL;
		}
	}
	if (!shutdown) {
		ret = i2c_smbus_write_byte_data(data->client, TMP105_REG_CONF,
						data->config & ~BIT(0));
		if (ret < 0) {
			pr_err("%s: Failed to turn off shutdown mode:%d",
			       __func__, ret);
			return -EINVAL;
		}
	}
	return ret;
}

static ssize_t tmp105_write(struct file *file, const char __user *buf,
			    size_t count, loff_t *ppos)
{
	char cmd[32];
	int ret;
	bool shutdown;
	struct tmp105_data *data =
		file->private_data; //pointer to the point from open() to access struct
	int temp;
	if (count >= sizeof(cmd))
		return -EINVAL;
	if (copy_from_user(cmd, buf, count))
		return -EFAULT;
	cmd[count] = '\0';
	shutdown = sysfs_streq(cmd, "shutdown");
	if (shutdown || sysfs_streq(cmd,"remove")) {
		ret = tmp105_mode_shutdown(data, shutdown);
		if (ret < 0) {
			pr_err("%s: Failed  resolution:%d", __func__, ret);
			return -EINVAL;
		}
	}
	else
	{
		ret = kstrtoint_from_user(buf, count, 10, &temp);
	if (ret) {
		pr_err("%s: Failed to read from user:%d", __func__, ret);
		return count;
	}
	if (temp < 9 | temp > 12) {
		pr_err("%s: Insert number between 9-12 to change resolution: inserted:%d",
		       __func__, temp);
		return -EINVAL;
	}
	ret = i2c_smbus_write_byte_data(data->client, TMP105_REG_CONF,
					res_val[temp - 9]);
	if (ret < 0) {
		pr_err("%s: Failed to change temperature resolution:%d",
		       __func__, ret);
		return -EINVAL;
	}
	}
	
	ret = init_conf_reg(data);
	if (ret < 0) {
		pr_err("%s: Failed to update new config:%d", __func__, ret);
		return count;
	}
	pr_info("%s: Resolution changed: 0x%02x new config\n", __func__,
		data->config);
	return count;
}
static int tmp105_release(struct inode *pinode, struct file *pf)
{
	pr_info("%s: File successfully released\n", __func__);
	return 0;
}
/*
 * Probe steps:
 *
 * 1. Check that the adapter supports reading and writing the one-byte
 *    configuration register and reading the two-byte temperature register.
 *    It returns an error value if either of those 2 is not true.
 *
 * 2. kzalloc() allocates the memory for struct tmp105_data.
 *
 * 3. i2c_set_clientdata() binds the client with data, so remove can get it
 *    back later and free the memory.
 *
 * 4. alloc_chrdev_region() reserves device numbers for my character driver.
 *    Linux picks a free major number and stores the pair in data->devt.
 *    Later, cdev_add() uses the same pair to connect the device number to
 *    my open(), read() and write() functions.
 *
 * 5. class_create() creates a class so the device can be used from user
 *    space and accessed through /dev.
 *
 * 6. init_conf_reg() reads the sensor's configuration register over I2C and
 *    saves it in data->config, so the driver knows how the sensor is set
 *    up. If the read fails, probe destroys the class, releases the device
 *    numbers and frees data.
 *
 * 7. cdev_init() prepares data->cdev and attaches the file operations
 *    table (myfops) to it. cdev_add() then connects data->devt to the cdev,
 *    so opening the device node calls my open(), read(), write() and
 *    release() functions. If cdev_add() fails, probe destroys the class,
 *    releases the device numbers and frees data.
 *
 * 8. device_create() creates the device under the class, and udev uses it
 *    to make the /dev/tmp105_0 node. If it fails, probe removes the cdev,
 *    destroys the class, releases the device numbers and frees data.
 */
static const struct file_operations myfops = { .open = tmp105_open,
					       .write = tmp105_write,
					       .read = tmp105_read,
					       .release = tmp105_release };
static int tmp105_probe(struct i2c_client *client)
{
	int ret = 0;

	if (!i2c_check_functionality(client->adapter,
				     I2C_FUNC_SMBUS_BYTE_DATA |
					     I2C_FUNC_SMBUS_READ_WORD_DATA)) {
		ret = -EOPNOTSUPP;
		pr_err("%s: I2C adapter lacks SMBus byte/word data support: %d\n",
		       __func__, ret);
		return ret;
	}

	struct tmp105_data *data;
	data = kzalloc(sizeof(*data), GFP_KERNEL);
	if (data == NULL) {
		ret = -ENOMEM;
		pr_err("%s: Data did not allocate: %d\n", __func__, ret);
		return ret;
	}
	data->client = client;
	i2c_set_clientdata(client, data);
	ret = alloc_chrdev_region(&data->devt, 0, 1, "tmp105");
	if (ret != 0) {
		pr_err("%s: Failed to reserve character device number: %d\n",
		       __func__, ret);
		goto err_free_data;
	}
	data->class = class_create("tmp105");
	if (IS_ERR(data->class)) {
		ret = PTR_ERR(data->class);
		pr_err("%s: Failed to create class: %d\n", __func__, ret);
		goto err_unregister_chrdev;
	}
	ret = init_conf_reg(data);
	if (ret != 0) {
		pr_err("%s: Failed to read from sensor configuration register: %d\n",
		       __func__, ret);
		goto err_class_destroy;
	}
	pr_info("%s: config = 0x%02x\n", __func__, data->config);
	pr_info("%s: Probed\n", __func__);
	cdev_init(
		&data->cdev,
		&myfops); // prepares data->cdev and attaches file operations table to it, sets up cdev
	ret = cdev_add( // connects that node’s major/minor number to your open(), read(), and write() callbacks.
		&data->cdev, data->devt, 1);
	if (ret != 0) {
		pr_err("%s: Failed to connect device driver (major/minor) to driver's file operations: %d\n",
		       __func__, ret);
		goto err_class_destroy;
	}
	my_device =
		device_create(data->class, NULL, data->devt, NULL, "tmp105_0");
	if (IS_ERR(my_device)) {
		ret = PTR_ERR(my_device);
		pr_err("%s: Failed to create device driver: %d\n", __func__,
		       ret);
		goto err_cdev_del;
	}

	return ret;
err_cdev_del:
	cdev_del(
		&data->cdev); //Removes the connection and prevents new opens. Files that are already open can still call your driver. Unregisters character device
err_class_destroy:
	class_destroy(data->class);
err_unregister_chrdev:
	unregister_chrdev_region(data->devt, 1);
err_free_data:
	i2c_set_clientdata(client, NULL);
	kfree(data);
	return ret;
}
static void tmp105_remove(struct i2c_client *client)
{
	struct tmp105_data *data = i2c_get_clientdata(client);
	device_destroy(data->class, data->devt);
	cdev_del(&data->cdev);
	class_destroy(data->class);
	unregister_chrdev_region(data->devt, 1);
	i2c_set_clientdata(client, NULL);
	kfree(data);
	pr_info("%s: Removed\n", __func__);
}
/*
 * I2C driver registration:
 *
 * 1. tmp105_driver describes this driver to the I2C core: its name, which
 *    devices it supports, and which functions to call.
 *
 * 2. .driver.name is the driver's name. It appears as
 *    /sys/bus/i2c/drivers/tmp105.
 *
 * 3. .of_match_table points to tmp105_idtable, so the I2C core can match
 *    this driver to "ti,tmp105" nodes in the device tree.
 *
 * 4. .probe is called when a matching device is found. .remove is called
 *    when the device is unbound or the module is unloaded.
 *
 * 5. module_i2c_driver() generates the module's init and exit functions.
 *    On load it registers tmp105_driver with i2c_add_driver(). On unload
 *    it unregisters it with i2c_del_driver().
 */
static struct i2c_driver tmp105_driver = {
    .driver = {
        .name = "tmp105",
        .of_match_table = tmp105_idtable,
    },
    .probe = tmp105_probe,
    .remove = tmp105_remove
};
MODULE_AUTHOR("Andrija Stanojkovic");
MODULE_DESCRIPTION("Driver for temperature sensor 105");
MODULE_LICENSE("GPL");
module_i2c_driver(tmp105_driver);
