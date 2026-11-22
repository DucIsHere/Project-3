package com.pandaismyname1.ultraterraforged.world.worldgen.landform;

import com.pandaismyname1.ultraterraforged.world.worldgen.cell.Cell;
import com.pandaismyname1.ultraterraforged.world.worldgen.heightmap.Heightmap;
import com.pandaismyname1.ultraterraforged.world.worldgen.noise.NoiseUtil;
import com.pandaismyname1.ultraterraforged.world.worldgen.noise.module.Noise;
import com.pandaismyname1.ultraterraforged.world.worldgen.terrain.Terrain;
import com.pandaismyname1.ultraterraforged.world.worldgen.terrain.TerrainCategory;
import com.pandaismyname1.ultraterraforged.world.worldgen.terrain.TerrainType;

import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;
import java.nio.file.Path;

/**
 * A distinct feature of the land, like a butte or a sea stack, shaped into the heightmap after the terrain types and
 * rivers.
 */
public interface Landform {

	final class InnerLandform {
		static final MethodHandle QUANTILE;
		static final MethodHandle SMOOTHSTEP;
		static final MethodHandle RANDOM;

		static {
            Linker linker = Linker.nativeLinker();
            // Load file .so / .dll chứa code C23 đã biên dịch
            SymbolLookup lib = SymbolLookup.libraryLookup(Path.of("natives/projectc.dll"), Arena.global());
			SymbolLookup libso = SymbolLookup.libraryLookup(Path.of("natives/projectc.so"), Arena.global());

            QUANTILE = linker.downcallHandle(
                lib.find("quantile").orElseThrow(),
                FunctionDescriptor.of(ValueLayout.JAVA_FLOAT, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_FLOAT)
            );

            SMOOTHSTEP = linker.downcallHandle(
                lib.find("smoothstep").orElseThrow(),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_FLOAT, ValueLayout.JAVA_FLOAT)
            );

            RANDOM = linker.downcallHandle(
                lib.find("random").orElseThrow(),
                FunctionDescriptor.of(ValueLayout.JAVA_FLOAT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT)
            );
        }
	}

	static float quantile(float[] samples, float share) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment seg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, samples);
            return (float) InnerLandform.QUANTILE.invokeExact(seg, samples.length, share);
        } catch (Throwable t) {
            throw new RuntimeException("Failed to invoke c_quantile via Panama", t);
        }
    }

    static void smoothstep(MemorySegment valuesIn, MemorySegment valuesOut, int count, float from, float to) {
        try {
            InnerLandform.SMOOTHSTEP.invokeExact(valuesIn, valuesOut, count, from, to);
        } catch (Throwable t) {
            throw new RuntimeException("Failed to invoke c_smoothstep_batch via Panama", t);
        }
    }

    // --- 3. CORE INTERFACE METHODS ---

    void apply(Cell cell, float x, float z, Heightmap heightmap);

    Landform mapNoise(Noise.Visitor visitor);


    // --- 4. CÁC HÀM STATIC UTILITY (Có thể gọi trực tiếp Landform.quantile(...)) ---

    static float quantile(Noise noise, float share) {
        int samples = 64;
        float[] values = new float[samples * samples];
        for (int i = 0; i < samples; i++) {
            for (int j = 0; j < samples; j++) {
                values[i * samples + j] = noise.compute(i * 97.0F - 3100.0F, j * 97.0F - 3100.0F, 0);
            }
        }
        // Gọi thẳng hàm native qsort tối ưu C23 qua Panama thay vì Arrays.sort Java
        return quantile(values, share);
    }

    static float random(int seed, int gridX, int gridZ, int purpose) {
        try {
            // Có thể dùng thẳng native hoặc giữ lại Java thuần tuý tùy ý bạn
            return (float) InnerLandform.RANDOM.invokeExact(seed, gridX, gridZ, purpose);
        } catch (Throwable t) {
            return (NoiseUtil.valCoord2D(seed + purpose * 1013, gridX, gridZ) + 1.0F) * 0.5F;
        }
    }

    static boolean isRollingLand(Terrain terrain) {
        TerrainCategory category = terrain.getCategory();
        boolean rolling = category == TerrainCategory.FLATLAND || category == TerrainCategory.LOWLAND;
        return rolling && !terrain.isVolcano() && !terrain.isWetland() && !terrain.includes(TerrainType.BADLANDS) && !terrain.includes(TerrainType.PLATEAU);
    }

    static float smoothstep(float value, float from, float to) {
        float t = Math.max(0.0F, Math.min(1.0F, (value - from) / (to - from)));
        return t * t * (3.0F - 2.0F * t);
    }
}