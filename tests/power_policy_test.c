/* 主机侧边界测试，在项目根目录用 C11 编译器运行。 */
#include <assert.h>
#include <math.h>
#include "../main/power_policy.h"

int main(void)
{
    config_t cfg = { .low_stop_mv = 6300, .low_lock_mv = 6100, .shutdown_mv = 6000 };
    assert(!must_power_off(false, 0.0f, &cfg));
    assert(must_power_off(true, 5.999f, &cfg));
    assert(!must_power_off(true, 6.000f, &cfg));
    cfg.shutdown_mv = 5800;  /* 即使配置尚未迁移，也不能跌破 6 V */
    assert(must_power_off(true, 5.999f, &cfg));
    cfg.shutdown_mv = 6050;
    assert(must_power_off(true, 6.049f, &cfg));
    assert(!must_power_off(true, 6.050f, &cfg));

    cfg.overvoltage_mv = 8500;
    assert(!overvoltage_latched(false, true, 8.40f, &cfg));
    assert(!overvoltage_latched(false, true, 8.50f, &cfg));
    assert(overvoltage_latched(false, true, 8.501f, &cfg));
    assert(overvoltage_latched(true, false, 0.0f, &cfg));
    assert(overvoltage_latched(true, true, 8.401f, &cfg));
    assert(!overvoltage_latched(true, true, 8.40f, &cfg));
    assert(!overvoltage_latched(true, true, 2100 * 0.004f, &cfg));
    assert(!overvoltage_latched(false, true, 2125 * 0.004f, &cfg));
    assert(overvoltage_latched(false, true, 8.50001f, &cfg));
    cfg.overvoltage_mv = 8450;
    assert(overvoltage_latched(false, true, 8.451f, &cfg));
    assert(!overvoltage_latched(true, true, 8.35f, &cfg));
    cfg.overvoltage_mv = 9800;
    assert(overvoltage_latched(false, true, 8.501f, &cfg));
    assert(wifi_tx_dbm_valid(20) && wifi_tx_dbm_valid(5) && !wifi_tx_dbm_valid(21));

    uint32_t since = 0;
    assert(!pause_network(false, true, 6.35f, 6300, &cfg, 10, &since));
    assert(pause_network(false, true, 6.30f, 6300, &cfg, 20, &since));
    assert(pause_network(true, true, 6.40f, 6300, &cfg, 100, &since));
    assert(pause_network(true, false, 6.40f, 6300, &cfg, 4000, &since));
    assert(pause_network(true, true, 6.40f, 6300, &cfg, 5100, &since));
    assert(pause_network(true, true, 6.40f, 6300, &cfg, 10099, &since));
    assert(!pause_network(true, true, 6.40f, 6300, &cfg, 10100, &since));
    cfg.low_stop_mv = 6550;
    assert(pause_network(false, true, 6.54f, 6300, &cfg, 10200, &since));
    assert(pause_network(true, true, 6.64f, 6300, &cfg, 20000, &since));

    /* 两种安装方向下，放电与充电的电池端估值应一致。 */
    for (int i = -3; i <= 3; ++i) {
        float a = (float)i;
        float forward = battery_terminal_v(7.4f - 0.1f * a, a, false);
        float reverse = battery_terminal_v(7.4f, -a, true);
        assert(fabsf(forward - reverse) < 0.00001f);
        assert(calibrated_current_a(a, false, 100) == calibrated_current_a(-a, true, 100));
        assert(fabsf(calibrated_current_a(-a, true, 100) - (a + 0.1f)) < 0.00001f);
    }
    return 0;
}
