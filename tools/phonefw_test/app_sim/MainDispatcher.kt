// Dispatchers.Main on the PC: one thread, as Android's main thread
@file:OptIn(kotlinx.coroutines.InternalCoroutinesApi::class)
package org.sichmesh.sim

import kotlinx.coroutines.MainCoroutineDispatcher
import kotlinx.coroutines.internal.MainDispatcherFactory
import java.util.concurrent.Executors
import kotlin.coroutines.CoroutineContext

object SimMain : MainCoroutineDispatcher() {
    val ex = Executors.newSingleThreadExecutor { r -> Thread(r, "main").apply { isDaemon = true } }
    override val immediate: MainCoroutineDispatcher get() = this
    override fun dispatch(context: CoroutineContext, block: Runnable) { ex.execute(block) }
}
class SimMainFactory : MainDispatcherFactory {
    override val loadPriority = 1000
    override fun createDispatcher(allFactories: List<MainDispatcherFactory>): MainCoroutineDispatcher = SimMain
}
