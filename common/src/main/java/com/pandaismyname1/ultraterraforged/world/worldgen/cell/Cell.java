package com.pandaismyname1.ultraterraforged.world.worldgen.cell;

import java.lang.foreign.*;
import java.lang.invoke.VarHandle;
import java.util.Set;

import com.google.common.util.concurrent.ClosingFuture;
import com.ibm.icu.impl.UResource;
import com.pandaismyname1.ultraterraforged.concurrent.Resource;
import com.pandaismyname1.ultraterraforged.concurrent.SimpleResource;
import com.pandaismyname1.ultraterraforged.concurrent.pool.ThreadLocalPool;
import com.pandaismyname1.ultraterraforged.world.worldgen.biome.type.BiomeType;
import com.pandaismyname1.ultraterraforged.world.worldgen.terrain.Terrain;
import com.pandaismyname1.ultraterraforged.world.worldgen.terrain.TerrainType;

public class Cell {
    public static final StructLayout CELL = MemoryLayout.structLayout(
            ValueLayout.JAVA_FLOAT.withName("height"),
            ValueLayout.JAVA_FLOAT.withName("localErosion"),
            ValueLayout.JAVA_FLOAT.withName("localErosion2"),
            ValueLayout.JAVA_FLOAT.withName("sediment"),
            ValueLayout.JAVA_FLOAT.withName("sediment2"),
            ValueLayout.JAVA_FLOAT.withName("gradient"),
            ValueLayout.JAVA_FLOAT.withName("regionMoisture"),
            ValueLayout.JAVA_FLOAT.withName("regionTemperature"),
            ValueLayout.JAVA_FLOAT.withName("continentId"),
            ValueLayout.JAVA_FLOAT.withName("continentNoise"),
            ValueLayout.JAVA_FLOAT.withName("continentEdge"),
            ValueLayout.JAVA_FLOAT.withName("continentalness"),
            ValueLayout.JAVA_FLOAT.withName("terrainRegionId"),
            ValueLayout.JAVA_FLOAT.withName("terrainRegionEdge"),
            ValueLayout.JAVA_LONG.withName("terrainRegionCenter"),
            ValueLayout.JAVA_FLOAT.withName("biomeRegionId"),
            ValueLayout.JAVA_FLOAT.withName("biomeRegionEdge"),
            ValueLayout.JAVA_FLOAT.withName("macroBiomeId"),
            ValueLayout.JAVA_FLOAT.withName("biomeVariant"),
            ValueLayout.JAVA_FLOAT.withName("riverDistance"),
            ValueLayout.JAVA_FLOAT.withName("waterLevel"),
            ValueLayout.JAVA_FLOAT.withName("riverBank"),
            ValueLayout.JAVA_INT.withName("coastFeature"),
            ValueLayout.JAVA_FLOAT.withName("riverWidth"),
            ValueLayout.JAVA_INT.withName("continentX"),
            ValueLayout.JAVA_INT.withName("continentZ"),
            ValueLayout.JAVA_BOOLEAN.withName("erosionMask"),
            MemoryLayout.paddingLayout(3),
            ValueLayout.JAVA_FLOAT.withName("terrainMask"),
            ValueLayout.JAVA_FLOAT.withName("borderMask"),
            ValueLayout.JAVA_FLOAT.withName("mountainChainAlpha"),
            ValueLayout.JAVA_FLOAT.withName("erosion"),
            ValueLayout.JAVA_FLOAT.withName("weirdness"),
            ValueLayout.JAVA_FLOAT.withName("temperature"),
            ValueLayout.JAVA_FLOAT.withName("moisture")
    );

    public static final VarHandle HEIGHT = CELL.varHandle(MemoryLayout.PathElement.groupElement("height"));
    public static final VarHandle LOCAL_EROSION = CELL.varHandle(MemoryLayout.PathElement.groupElement("localErosion"));
    public static final VarHandle LOCAL_EROSION2 = CELL.varHandle(MemoryLayout.PathElement.groupElement("localErosion2"));
    public static final VarHandle SEDIMENT = CELL.varHandle(MemoryLayout.PathElement.groupElement("sediment"));
    public static final VarHandle SEDIMENT2 = CELL.varHandle(MemoryLayout.PathElement.groupElement("sediment2"));
    public static final VarHandle GRADIENT = CELL.varHandle(MemoryLayout.PathElement.groupElement("gradient"));
    public static final VarHandle REGION_MOISTURE = CELL.varHandle(MemoryLayout.PathElement.groupElement("regionMoisture"));
    public static final VarHandle REGION_TEMPERATURE = CELL.varHandle(MemoryLayout.PathElement.groupElement("regionTemperature"));
    public static final VarHandle CONTINENT_ID = CELL.varHandle(MemoryLayout.PathElement.groupElement("continentId"));
    public static final VarHandle CONTINENT_NOISE = CELL.varHandle(MemoryLayout.PathElement.groupElement("continentNoise"));
    public static final VarHandle CONTINENT_EDGE = CELL.varHandle(MemoryLayout.PathElement.groupElement("continentEdge"));
    public static final VarHandle CONTINENTALNESS = CELL.varHandle(MemoryLayout.PathElement.groupElement("continentalness"));
    public static final VarHandle TERRAIN_REGION_ID = CELL.varHandle(MemoryLayout.PathElement.groupElement("terrainRegionId"));
    public static final VarHandle TERRAIN_REGION_EDGE = CELL.varHandle(MemoryLayout.PathElement.groupElement("terrainRegionEdge"));
    public static final VarHandle TERRAIN_REGION_CENTER = CELL.varHandle(MemoryLayout.PathElement.groupElement("terrainRegionCenter"));
    public static final VarHandle BIOME_REGION_ID = CELL.varHandle(MemoryLayout.PathElement.groupElement("biomeRegionId"));
    public static final VarHandle BIOME_REGION_EDGE = CELL.varHandle(MemoryLayout.PathElement.groupElement("biomeRegionEdge"));
    public static final VarHandle MACRO_BIOME_ID = CELL.varHandle(MemoryLayout.PathElement.groupElement("macroBiomeId"));
    public static final VarHandle BIOME_VARIANT = CELL.varHandle(MemoryLayout.PathElement.groupElement("biomeVariant"));
    public static final VarHandle RIVER_DISTANCE = CELL.varHandle(MemoryLayout.PathElement.groupElement("riverDistance"));
    public static final VarHandle WATER_LEVEL =  CELL.varHandle(MemoryLayout.PathElement.groupElement("waterLevel"));
    public static final VarHandle RIVER_BANK = CELL.varHandle(MemoryLayout.PathElement.groupElement("riverBank"));
    public static final VarHandle COAST_FEATURE = CELL.varHandle(MemoryLayout.PathElement.groupElement("coastFeature"));
    public static final VarHandle RIVER_WIDTH = CELL.varHandle(MemoryLayout.PathElement.groupElement("riverWidth"));
    public static final VarHandle CONTINENT_X = CELL.varHandle(MemoryLayout.PathElement.groupElement("continentX"));
    public static final VarHandle CONTINENT_Z = CELL.varHandle(MemoryLayout.PathElement.groupElement("continentZ"));
    public static final VarHandle EROSION_MASK = CELL.varHandle(MemoryLayout.PathElement.groupElement("erosionMask"));
    public static final VarHandle TERRAIN_MASK = CELL.varHandle(MemoryLayout.PathElement.groupElement("terrainMask"));
    public static final VarHandle BORDER_MASK = CELL.varHandle(MemoryLayout.PathElement.groupElement("borderMask"));
    public static final VarHandle MOUNTAIN_CHAIN_ALPHA = CELL.varHandle(MemoryLayout.PathElement.groupElement("mountainChainAlpha"));
    public static final VarHandle EROSION = CELL.varHandle(MemoryLayout.PathElement.groupElement("erosion"));
    public static final VarHandle WEIRDNESS = CELL.varHandle(MemoryLayout.PathElement.groupElement("weirdness"));
    public static final VarHandle TEMPERATURE = CELL.varHandle(MemoryLayout.PathElement.groupElement("temperature"));
    public static final VarHandle MOISTURE = CELL.varHandle(MemoryLayout.PathElement.groupElement("moisture"));

    private static final Cell DEFAULTS = new Cell();
    private static final Cell EMPTY = new Cell() {

    	@Override
        public boolean isAbsent() {
            return true;
        }
    };
    private static final ThreadLocalPool<Cell> POOL = new ThreadLocalPool<>(32, Cell::new, Cell::reset);
    public static final ThreadLocal<Resource<Cell>> LOCAL = ThreadLocal.withInitial(() -> {
        return new SimpleResource<>(new Cell(), Cell::reset);
    });
    public float height;
    @Deprecated
    public float localErosion;
    public float localErosion2;
    @Deprecated
    public float sediment;
    public float sediment2;
    public float gradient;
    public float regionMoisture;
    public float regionTemperature;
    public float continentId;
    public float continentNoise;
    public float continentEdge;
    public float continentalness;
    public float terrainRegionId;
    public float terrainRegionEdge;
    public long terrainRegionCenter;
    public float biomeRegionId;
    public float biomeRegionEdge;
    public float macroBiomeId;
    // 0 to 1 per biome region, independent of its climate: picks vanilla's normal or variant biome there
    public float biomeVariant;
    public float riverDistance;
    // the surface of a river, lake or wetland above the sea, as a height; 0 elsewhere
    public float waterLevel;
    // how far from the middle of the nearest river or lake, as a share of the width of its water and banks: below 1 on
    // the bed and banks, 1 at their outer edge, and FAR away from any
    public float riverBank;
    // which reshaping of the coast made this place: see CoastShaper
    public int coastFeature;
    // the width of the water and banks of the river nearest the middle of, either side of its middle, in blocks
    public float riverWidth;
    public static final float FAR = 100.0F;
    public int continentX;
    public int continentZ;
    public boolean erosionMask;
    public Terrain terrain;
    public float terrainMask;
    //TODO
    public float borderMask;
    @Deprecated
    public float mountainChainAlpha;
    public BiomeType biomeType;
    public float erosion;
    public float weirdness;
    public float temperature;
    public float moisture;
    
    public Cell() {
        this.regionMoisture = 0.5F;
        this.regionTemperature = 0.5F;
        this.biomeRegionEdge = 1.0F;
        this.riverDistance = 1.0F;
        this.riverBank = FAR;
        this.erosionMask = false;
        this.terrain = TerrainType.NONE;
        this.terrainMask = 1.0F;
        this.biomeType = BiomeType.GRASSLAND;
    }
    
    public void copyFrom(Cell other) {
        this.height = other.height;
        this.localErosion = other.localErosion;
        this.localErosion2 = other.localErosion2;
        this.sediment = other.sediment;
        this.sediment2 = other.sediment2;
        this.gradient = other.gradient;
        this.regionMoisture = other.regionMoisture;
        this.regionTemperature = other.regionTemperature;
        this.continentId = other.continentId;
        this.continentNoise = other.continentNoise;
        this.continentEdge = other.continentEdge;
        this.continentalness = other.continentalness;
        this.terrainRegionId = other.terrainRegionId;
        this.terrainRegionEdge = other.terrainRegionEdge;
        this.terrainRegionCenter = other.terrainRegionCenter;
        this.biomeRegionId = other.biomeRegionId;
        this.biomeRegionEdge = other.biomeRegionEdge;
        this.macroBiomeId = other.macroBiomeId;
        this.biomeVariant = other.biomeVariant;
        this.riverDistance = other.riverDistance;
        this.waterLevel = other.waterLevel;
        this.riverBank = other.riverBank;
        this.coastFeature = other.coastFeature;
        this.riverWidth = other.riverWidth;
        this.continentX = other.continentX;
        this.continentZ = other.continentZ;
        this.erosionMask = other.erosionMask;
        this.terrain = other.terrain;
        this.terrainMask = other.terrainMask;
        this.borderMask = other.borderMask;
        this.biomeType = other.biomeType;
        this.erosion = other.erosion;
        this.weirdness = other.weirdness;
        this.temperature = other.temperature;
        this.moisture = other.moisture;
    }

    public Cell reset() {
        this.copyFrom(Cell.DEFAULTS);
        return this;
    }

    @Deprecated(forRemoval = true)
    public boolean isAbsent() {
        return false;
    }

    @Deprecated(forRemoval = true)
    public static Cell empty() {
        return Cell.EMPTY;
    }

    public static Resource<Cell> getResource() {
        Resource<Cell> resource = Cell.LOCAL.get();
        if (resource.isOpen()) {
            return Cell.POOL.get();
        }
        return resource;
    }
    
    public interface Visitor {
        void visit(Cell cell, int x, int z);
    }
}
