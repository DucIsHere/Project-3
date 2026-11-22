package com.pandaismyname1.ultraterraforged.world.worldgen.tile.filter;

import java.lang.invoke.MethodHandle;
import java.lang.invoke.VarHandle;
import java.lang.foreign.*;

import com.pandaismyname1.ultraterraforged.world.worldgen.cell.Cell;
import com.pandaismyname1.ultraterraforged.world.worldgen.noise.NoiseUtil;

public interface Modifier {
    public static final StructLayout MODIFIER = MemoryLayout.structLayout(
            ValueLayout.JAVA_FLOAT.withName("min"),
            ValueLayout.JAVA_FLOAT.withName("max"),
            ValueLayout.JAVA_FLOAT.withName("range"),
            ValueLayout.JAVA_BOOLEAN.withName("invert")
    );

    public static final VarHandle MD_MIN = MODIFIER.varHandle(MemoryLayout.PathElement.groupElement("min"));
    public static final VarHandle MD_MAX = MODIFIER.varHandle(MemoryLayout.PathElement.groupElement("max"));
    public static final VarHandle MD_RANGE = MODIFIER.varHandle(MemoryLayout.PathElement.groupElement("range"));
    public static final VarHandle MD_INVERT = MODIFIER.varHandle(MemoryLayout.PathElement.groupElement("invert"));

    public float getValueModifier(float value);
    
    default float modify(Cell cell, float value) {
    	float strengthModifier = 1.0F;
        float erosionModifier = cell.terrain.erosionModifier();
        if (erosionModifier != 1.0F) {
            float alpha = NoiseUtil.map(cell.terrainRegionEdge, 0.0F, 0.15F, 0.15F);
            strengthModifier = NoiseUtil.lerp(1.0F, erosionModifier, alpha);
        }
        if (cell.riverDistance < 0.1F) {
            strengthModifier *= NoiseUtil.map(cell.riverDistance, 0.002F, 0.1F, 0.098F);
        }
        return this.getValueModifier(cell.height) * strengthModifier * value;
    }
    
    default Modifier invert() {
        return v -> 1.0F - this.getValueModifier(v);
    }
    
    public static Modifier range(float minValue, float maxValue) {
        return new Modifier() {
            private final float min = minValue;
            private final float max = maxValue;
            private final float range = maxValue - minValue;
            
            @Override
            public float getValueModifier(float value) {
                if (value > this.max) {
                    return 1.0F;
                }
                if (value < this.min) {
                    return 0.0F;
                }
                return (value - this.min) / this.range;
            }
        };
    }
}
