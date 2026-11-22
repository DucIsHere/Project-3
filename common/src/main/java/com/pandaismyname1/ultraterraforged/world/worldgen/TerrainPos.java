package com.pandaismyname1.ultraterraforged.world.worldgen;

import com.pandaismyname1.ultraterraforged.world.worldgen.cell.Cell;
import com.pandaismyname1.ultraterraforged.world.worldgen.heightmap.Levels;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Size;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Tile;
import com.pandaismyname1.ultraterraforged.world.worldgen.noise.NoiseUtil;

import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;

public class TerrainPos {
    static MethodHandle AT;
    static MethodHandle RESET;

    static {
        Linker linker = Linker.nativeLinker();

        SymbolLookup lib = SymbolLookup.libraryLookup(Path.of("natives/projectc.dll"), Arena.global());
        SymbolLookup libso = SymbolLookup.libraryLookup(Path.of("natives/projectc.so"), Arena.global());

        AT = linker.downcallHandle(
                lib.find("at").orElseThrow(),
                FunctionDescriptor.ofVoid(ValueLayout.JAVA_FLOAT, ValueLayout.ADDRESS, ValueLayout.JAVA_FLOAT, ValueLayout.JAVA_FLOAT, ValueLayout.ADDRESS)
        );

        RESET = linker.downcallHandle(
                lib.find("reset").orElseThrow(),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );
    }
}
