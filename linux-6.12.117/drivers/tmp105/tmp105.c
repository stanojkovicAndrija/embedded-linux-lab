#include <linux/module.h>
#include <linux/cdev.h> /* struct cdev */
#include <linux/i2c.h> /* struct i2c_client */
#include <linux/types.h> /* dev_t, u8 */
MODULE_AUTHOR("Andrija Stanojkovic");
MODULE_DESCRIPTION("Driver for temperature sensor 105");
MODULE_LICENSE("GPL");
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
static const struct of_device_id tmp105_idtable[] = { { .compatible =
								"ti,tmp105" },
						      {} };
MODULE_DEVICE_TABLE(of, tmp105_idtable);
static int tmp105_open(struct inode *, struct file *)
{
	pr_info("%s: File successfully opened\n", __func__);
	return 0;
}
static ssize_t tmp105_read(struct file *, char *, size_t, loff_t *)
{
	pr_info("%s: Read succeeded\n", __func__);
	return 0;
}
static ssize_t tmp105_write(struct file *file, const char __user *buf,
			   size_t count, loff_t *ppos)
{
	pr_info("%s: Wrote succeeded: %zu bytes received\n", __func__, count);
	return count;
}
static int tmp105_release(struct inode *pinode, struct file *pf)
{
	pr_info("%s: File successfully opened\n", __func__);
	return 0;
}
static int init_hw(struct tmp105_data *data)
{
	int ret = 0;
	ret = i2c_smbus_read_byte_data(data->client, 0x01);
	if (ret < 0) {
		return ret;
	}
	data->config = ret;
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
 * 6. init_hw() reads the sensor's configuration register over I2C and
 *    saves it in data->config, so the driver knows how the sensor is set
 *    up. If the read fails, probe destroys the class, releases the device
 *    numbers and frees data.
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
	ret = init_hw(data);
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
	pr_info("%s: Probed1\n", __func__);
	ret = cdev_add( // connects that node’s major/minor number to your open(), read(), and write() callbacks.
		&data->cdev, data->devt,
		1); 
	pr_info("%d: Probed12\n", ret);
        if (ret != 0) {
		pr_err("%s: Failed to connect device driver (major/minor) to driver's file operations: %d\n",
		       __func__, ret);
		goto err_class_destroy;
	}
    my_device = device_create(data->class, NULL, data->devt, NULL, "tmp105_0");
    if(IS_ERR(my_device)){
        ret = PTR_ERR(my_device);
		pr_err("%s: Failed to connect device driver (major/minor) to driver's file operations: %d\n",__func__, ret);
        goto err_class_destroy;
    }
    
	return ret;
err_device_destroy:
    device_destroy(data->class, data->devt);
err_class_destroy:
	class_destroy(data->class);
err_unregister_chrdev:
	unregister_chrdev_region(data->devt, 1);
err_free_data:
	i2c_set_clientdata(client, NULL);
	kfree(data);
	return ret;
}

/*
 * Remove: release the device numbers and free the memory allocated with
 * kzalloc() in probe.
 */
static void tmp105_remove(struct i2c_client *client)
{
	struct tmp105_data *data = i2c_get_clientdata(client);
    device_destroy(data->class, data->devt);
	unregister_chrdev_region(data->devt, 1);
	kfree(data);
	pr_info("%s: Removed\n", __func__);
}
static struct i2c_driver tmp105_driver = {
    .driver = {
        .name = "tmp105",
        .of_match_table = tmp105_idtable,
    },
    .probe = tmp105_probe,
    .remove = tmp105_remove
};


module_i2c_driver(tmp105_driver);
