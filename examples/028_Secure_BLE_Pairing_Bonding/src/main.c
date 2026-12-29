/* SPDX-License-Identifier: Apache-2.0 */

#include <errno.h>
#include <string.h>

#include <zephyr/bluetooth/addr.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/console/console.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/printk.h>

#define APP_VERSION "0.1.0"
#define COMMAND_MAX_LENGTH 160
#define LOOPBACK_MAX_LENGTH 244
#define CLEAR_CONFIRMATION "CONFIRM-BOND-CLEAR-028"

#define BT_UUID_NUS_SERVICE_VAL \
	BT_UUID_128_ENCODE(0x6e400001, 0xb5a3, 0xf393, 0xe0a9, 0xe50e24dcca9e)
#define BT_UUID_NUS_RX_VAL \
	BT_UUID_128_ENCODE(0x6e400002, 0xb5a3, 0xf393, 0xe0a9, 0xe50e24dcca9e)
#define BT_UUID_NUS_TX_VAL \
	BT_UUID_128_ENCODE(0x6e400003, 0xb5a3, 0xf393, 0xe0a9, 0xe50e24dcca9e)

static struct bt_uuid_128 nus_service_uuid = BT_UUID_INIT_128(BT_UUID_NUS_SERVICE_VAL);
static struct bt_uuid_128 nus_rx_uuid = BT_UUID_INIT_128(BT_UUID_NUS_RX_VAL);
static struct bt_uuid_128 nus_tx_uuid = BT_UUID_INIT_128(BT_UUID_NUS_TX_VAL);

static struct bt_conn *current_conn;
static bool advertising;
static bool notify_enabled;
static unsigned int pairing_count;
static unsigned int bond_count;

static void count_bond(const struct bt_bond_info *info, void *data)
{
	ARG_UNUSED(info);
	unsigned int *count = data;
	(*count)++;
}

static unsigned int refresh_bond_count(void)
{
	unsigned int count = 0;
	bt_foreach_bond(BT_ID_DEFAULT, count_bond, &count);
	bond_count = count;
	return count;
}

static void ccc_changed(const struct bt_gatt_attr *attr, uint16_t value)
{
	ARG_UNUSED(attr);
	notify_enabled = value == BT_GATT_CCC_NOTIFY;
	printk("OK BLE NOTIFY=%s ENCRYPT_REQUIRED=1\n", notify_enabled ? "ON" : "OFF");
}

static ssize_t receive_encrypted(struct bt_conn *conn, const struct bt_gatt_attr *attr,
				 const void *buf, uint16_t len, uint16_t offset, uint8_t flags)
{
	ARG_UNUSED(attr);
	ARG_UNUSED(flags);
	if (offset != 0U) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	if (len > LOOPBACK_MAX_LENGTH) return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
	bt_security_t level = bt_conn_get_security(conn);
	printk("OK BLE RX LEN=%u SECURITY=L%u DATA=%.*s\n", len, level, len, (const char *)buf);
	if (!notify_enabled) return len;
	int rc = bt_gatt_notify(conn, attr + 2, buf, len);
	if (rc) {
		printk("ERR BLE LOOPBACK_NOTIFY=%d\n", rc);
		return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
	}
	printk("OK BLE LOOPBACK_TX LEN=%u SECURITY=L%u\n", len, level);
	return len;
}

BT_GATT_SERVICE_DEFINE(secure_nus,
	BT_GATT_PRIMARY_SERVICE(&nus_service_uuid),
	BT_GATT_CHARACTERISTIC(&nus_rx_uuid.uuid,
		BT_GATT_CHRC_WRITE | BT_GATT_CHRC_WRITE_WITHOUT_RESP,
		BT_GATT_PERM_WRITE_ENCRYPT, NULL, receive_encrypted, NULL),
	BT_GATT_CHARACTERISTIC(&nus_tx_uuid.uuid,
		BT_GATT_CHRC_NOTIFY, BT_GATT_PERM_NONE, NULL, NULL, NULL),
	BT_GATT_CCC(ccc_changed, BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT),
);

static const struct bt_data advertisement[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, BT_UUID_NUS_SERVICE_VAL),
};

static const struct bt_data scan_response[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

static int start_advertising(void)
{
	if (advertising) return 0;
	int rc = bt_le_adv_start(BT_LE_ADV_CONN_FAST_1, advertisement,
				 ARRAY_SIZE(advertisement), scan_response, ARRAY_SIZE(scan_response));
	if (rc) {
		printk("ERR BT ADVERTISE_START=%d\n", rc);
		return rc;
	}
	advertising = true;
	printk("OK BT ADVERTISING=ON NAME=%s ENCRYPTED_NUS=1\n", CONFIG_BT_DEVICE_NAME);
	return 0;
}

static void connected(struct bt_conn *conn, uint8_t error)
{
	if (error) {
		advertising = false;
		printk("ERR BT CONNECT=%u\n", error);
		return;
	}
	advertising = false;
	current_conn = bt_conn_ref(conn);
	printk("OK BT CONNECTED PEER=%s SECURITY=L%u\n",
	       bt_conn_dst_str(conn), bt_conn_get_security(conn));
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);
	printk("OK BT DISCONNECTED REASON=%u\n", reason);
	notify_enabled = false;
	if (current_conn) {
		bt_conn_unref(current_conn);
		current_conn = NULL;
	}
}

static void restart_advertising(struct k_work *work)
{
	ARG_UNUSED(work);
	(void)start_advertising();
}

static K_WORK_DEFINE(advertising_work, restart_advertising);

static void connection_recycled(void)
{
	k_work_submit(&advertising_work);
}

static void security_changed(struct bt_conn *conn, bt_security_t level,
			     enum bt_security_err error)
{
	if (error) {
		printk("ERR BT SECURITY LEVEL=L%u ERROR=%u\n", level, error);
		return;
	}
	printk("OK BT SECURITY LEVEL=L%u ENCRYPTED=%d\n", level, level >= BT_SECURITY_L2);
}

BT_CONN_CB_DEFINE(connection_callbacks) = {
	.connected = connected,
	.disconnected = disconnected,
	.recycled = connection_recycled,
	.security_changed = security_changed,
};

static void auth_cancel(struct bt_conn *conn)
{
	printk("ERR BT PAIRING_CANCELLED PEER=%s\n", bt_conn_dst_str(conn));
}

static void pairing_complete(struct bt_conn *conn, bool bonded)
{
	pairing_count++;
	refresh_bond_count();
	printk("OK BT PAIRING_COMPLETE BONDED=%d SECURITY=L%u BONDS=%u PAIRINGS=%u\n",
	       bonded, bt_conn_get_security(conn), bond_count, pairing_count);
}

static void pairing_failed(struct bt_conn *conn, enum bt_security_err reason)
{
	printk("ERR BT PAIRING_FAILED REASON=%u PEER=%s\n", reason, bt_conn_dst_str(conn));
}

static struct bt_conn_auth_cb auth_callbacks = {
	.cancel = auth_cancel,
};

static struct bt_conn_auth_info_cb auth_info_callbacks = {
	.pairing_complete = pairing_complete,
	.pairing_failed = pairing_failed,
};

static void print_info(void)
{
	bt_addr_le_t address;
	size_t count = 1;
	refresh_bond_count();
	printk("OK BOARD=kit_pse84_ai APP=secure_ble_pairing_bonding VERSION=%s\n", APP_VERSION);
	bt_id_get(&address, &count);
	if (count == 1)
		printk("OK BT IDENTITY=%s\n", bt_addr_le_str(&address));
	printk("OK BT POLICY SC_ONLY=1 BONDABLE=1 GATT_ENCRYPT_REQUIRED=1 SETTINGS_OFFSET=0x1f00000\n");
	printk("OK BT BONDS=%u PAIRINGS=%u CONNECTED=%d SECURITY=L%u\n", bond_count,
	       pairing_count, current_conn != NULL,
	       current_conn ? bt_conn_get_security(current_conn) : BT_SECURITY_L1);
}

static void handle_command(char *command)
{
	if (!strcmp(command, "info") || !strcmp(command, "bt status")) {
		print_info();
	} else if (!strcmp(command, "bt bonds")) {
		printk("OK BT BONDS=%u\n", refresh_bond_count());
	} else if (!strcmp(command, "bt bond clear " CLEAR_CONFIRMATION)) {
		if (current_conn) {
			printk("ERR BT BOND_CLEAR CONNECTED=1\n");
			return;
		}
		int rc = bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
		if (rc) printk("ERR BT BOND_CLEAR=%d\n", rc);
		else printk("OK BT BOND_CLEAR BONDS=%u\n", refresh_bond_count());
	} else if (!strncmp(command, "bt bond clear", 13)) {
		printk("ERR BT BOND_CLEAR CONFIRMATION_REQUIRED=1\n");
	} else if (!strcmp(command, "help")) {
		printk("INFO COMMANDS=info;bt status;bt bonds;bt bond clear " CLEAR_CONFIRMATION ";help\n");
	} else {
		printk("ERR UNSUPPORTED %s\n", command);
	}
}

int main(void)
{
	char command[COMMAND_MAX_LENGTH];
	size_t length = 0;
	console_init();
	int rc = bt_enable(NULL);
	if (rc) {
		printk("FAIL BT ENABLE=%d\n", rc);
		return 0;
	}
	rc = bt_conn_auth_cb_register(&auth_callbacks);
	if (rc) printk("ERR BT AUTH_CB=%d\n", rc);
	rc = bt_conn_auth_info_cb_register(&auth_info_callbacks);
	if (rc) printk("ERR BT AUTH_INFO_CB=%d\n", rc);
	rc = settings_load();
	if (rc) {
		printk("FAIL BT SETTINGS_LOAD=%d\n", rc);
		return 0;
	}
	print_info();
	(void)start_advertising();
	for (;;) {
		uint8_t c = console_getchar();
		if (c == '\r' || c == '\n') {
			if (length) {
				command[length] = '\0';
				handle_command(command);
				length = 0;
			}
		} else if (c >= 32 && c <= 126 && length < sizeof(command) - 1) {
			command[length++] = c;
		} else {
			length = 0;
			printk("ERR COMMAND\n");
		}
	}
}
