/* Marvell additions the ROM's libhardware_legacy exported (unused, kept so
 * nothing that looks for them fails to load) */
int bt_set_drvarg(const char *arg) { (void)arg; return 0; }
int wifi_set_drvarg(const char *arg) { (void)arg; return 0; }
int wifi_set_svc_args(const char *arg) { (void)arg; return 0; }
static int dbg;
void setDbg(int level) { dbg = level > 2 ? 0 : 1; }
