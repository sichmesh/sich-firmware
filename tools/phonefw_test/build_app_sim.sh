#!/bin/bash
# compiles the app's update code (FwUpdate.kt, FwFeed.kt, Device.kt, Chunks.kt, Proto.kt - unchanged) with the PC
# stand-ins in app_sim/ against org.json (OJ = a folder of compiled org.json classes), with Gradle's Kotlin 2.0.21
set -e
T=$(cd "$(dirname "$0")" && pwd); APP=${APP:?set APP to sich-mesh-android}; OJ=${OJ:?set OJ to compiled org.json}; O=${O:-${TMPDIR:-/tmp}/sich_phonefw/app}
G=${G:-/opt/gradle-8.14.3/lib}
A=$APP/app/src/main/java/org/sichmesh/app
CP="$G/kotlin-stdlib-2.0.21.jar:$G/kotlinx-coroutines-core-jvm-1.6.4.jar:$OJ"
KC="$G/kotlin-compiler-embeddable-2.0.21.jar:$G/kotlin-stdlib-2.0.21.jar:$G/kotlin-script-runtime-2.0.21.jar:$G/kotlin-reflect-2.0.21.jar:$G/kotlin-daemon-embeddable-2.0.21.jar:$G/trove4j-1.0.20200330.jar:$G/annotations-24.0.1.jar:$G/kotlinx-coroutines-core-jvm-1.6.4.jar"
rm -rf $O; mkdir -p $O
java -cp "$KC" org.jetbrains.kotlin.cli.jvm.K2JVMCompiler -no-stdlib -no-reflect -jvm-target 17 -cp "$CP" -d $O \
  $A/data/FwUpdate.kt $A/data/FwFeed.kt $A/data/Device.kt $A/link/Chunks.kt $A/link/Proto.kt \
  $T/app_sim/Shims.kt $T/app_sim/MainDispatcher.kt $T/app_sim/LinkStub.kt $T/app_sim/link/DeviceLink.kt $T/app_sim/Main.kt
cp -r $T/app_sim/META-INF $O/
echo "java -cp $O:$CP org.sichmesh.sim.MainKt <firmware dir> <sim-s3 old> <sim-heltec old> <sim-s3 same>"
