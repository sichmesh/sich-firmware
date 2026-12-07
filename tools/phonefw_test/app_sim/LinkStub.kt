// The phone link without the radio: the app's own chunks (Chunks.kt, Assembler) to the simulated device
// (sim.cpp, the device's phonelink_core.h) and back. What a radio does wrong is put in on purpose (faults).
package org.sichmesh.app

import org.sichmesh.app.link.DeviceLink

object LinkHub {
    var link: DeviceLink? = null
}
