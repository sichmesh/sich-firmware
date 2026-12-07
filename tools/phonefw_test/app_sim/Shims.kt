// The few Android / Compose pieces FwUpdate.kt and Device.kt touch, for the PC (tools/phonefw_test/app_sim)
package androidx.compose.runtime

import kotlin.reflect.KProperty

interface State<T> { val value: T }
interface MutableState<T> : State<T> { override var value: T }
private class Box<T>(@Volatile override var value: T) : MutableState<T>
fun <T> mutableStateOf(v: T): MutableState<T> = Box(v)
operator fun <T> State<T>.getValue(thisObj: Any?, property: KProperty<*>): T = value
operator fun <T> MutableState<T>.setValue(thisObj: Any?, property: KProperty<*>, value: T) { this.value = value }
