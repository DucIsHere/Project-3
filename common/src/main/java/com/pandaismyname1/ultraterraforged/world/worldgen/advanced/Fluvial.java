package com.pandaismyname1.ultraterraforged.world.worldgen.advanced;

import java.lang.invoke.MethodHandle;
import java.util.function.IntFunction;
import java.lang.foreign.*;
import java.lang.invoke.VarHandle;

import com.pandaismyname1.ultraterraforged.world.worldgen.cell.Cell;
import com.pandaismyname1.ultraterraforged.world.worldgen.heightmap.Levels;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Size;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Tile;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.filter.Filter;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.filter.Modifier;
import com.pandaismyname1.ultraterraforged.data.preset.settings.ErosionSettings;

public class Fluvial implements Filter {
    private static final StructLayout FLUVIAL = MemoryLayout.structLayout(
            ValueLayout.JAVA_FLOAT.withName("FLUVIAL_K"),
            ValueLayout.JAVA_FLOAT.withName("FLUVIAL_M"),
            ValueLayout.JAVA_FLOAT.withName("FLUVIAL_N"),
            ValueLayout.JAVA_FLOAT.withName("MAX_INCISION"),
            ValueLayout.JAVA_FLOAT.withName("MAX_DRAINAGE"),
            ValueLayout.JAVA_FLOAT.withName("TRANSPOT_COEF"),
            ValueLayout.JAVA_FLOAT.withName("DEPOSIT_RATE"),
            ValueLayout.JAVA_FLOAT.withName("MIN_CAPACITY"),
            ValueLayout.JAVA_FLOAT.withName("DIFFUSION_D"),
            ValueLayout.JAVA_INT.withName("CARVE_ITERS"),
            ValueLayout.JAVA_INT.withName("SETTLE_ITERS"),
            ValueLayout.JAVA_INT.withName("BORDER_MARGIN"),
            ValueLayout.JAVA_FLOAT.withName("EPS"),
            ValueLayout.JAVA_INT.withName("seed"),
            ValueLayout.JAVA_INT.withName("mapSize"),
            MemoryLayout.paddingLayout(4)
    );

    private static final VarHandle VH_K = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("FLUVIAL_K"));
    private static final VarHandle VH_M = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("FLUVIAL_M"));
    private static final VarHandle VH_N = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("FLUVIAL_N"));
    private static final VarHandle MAX_IN = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("MAX_INCISION"));
    private static final VarHandle MAX_DRAIN = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("MAX_DRAINAGE"));
    private static final VarHandle TRANSPOT = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("TRANSPOT_COEF"));
    private static final VarHandle DEPOSIT = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("DEPOSIT_RATE"));
    private static final VarHandle CAPACITY = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("MIN_CAPACITY"));
    private static final VarHandle DIFFUSION = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("DIFFUSION_D"));
    private static final VarHandle CARVE = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("CARVE_ITERS"));
    private static final VarHandle SETTLE = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("SETTLE_ITERS"));
    private static final VarHandle BORDER = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("BORDER_MARGIN"));
    private static final VarHandle EPS = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("EPS"));
    private static final VarHandle SEED = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("seed"));
    private static final VarHandle MAPSIZE = FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement("mapSize"));

    private final int seed;
    private final int mapSize;
    private final ErosionSettings.Fluvial settings;
    private Modifier modifier;

    private static final MethodHandle MH_CARVE = Carve();
    private static final MethodHandle MH_LOCAL_MAX_SLOPE = maxSlope();
    private static final MethodHandle MH_IN_BOUND = inBound();
    private static final MethodHandle MH_TRANSPOT_SEDIMENT = transpot();
    private static final MethodHandle MH_DIFFUSION = diffusion();
    private static final MethodHandle MH_COMPUTE_FLOW = compute();
    private static final MethodHandle MH_DESCENDING = descending();
    private static final MethodHandle MH_FLOW = flow();

    public Fluvial(int seed, int size, ErosionSettings.Fluvial settings, Modifier modifier) {
        this.seed = seed;
        this.mapSize = getMapSize();
        this.settings = settings;
        this.modifier = modifier;
    }

    public int getMapSize() {
        return this.mapSize;
    }
    private static VarHandle varHandle(String fieldName) {
        return FLUVIAL.varHandle(MemoryLayout.PathElement.groupElement(fieldName));
    }

    private static MethodHandle maxSlope() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("local_max_slope"), Arena.global());
        MemorySegment symbol = lookup.find("local_max_slope").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: local_max_slope"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
    }

    private static MethodHandle Carve() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("fluvial"), Arena.global());
        MemorySegment symbol = lookup.find("stream_power_carve").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: stream_power_carve"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
    }

    private static MethodHandle inBound() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("inBound"), Arena.global());
        MemorySegment symbol = lookup.find("inBound").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: inBound"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
    }

    private static MethodHandle transpot() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("fluvial_transpot_sediment"), Arena.global());
        MemorySegment symbol = lookup.find("fluvial_transpot_sediment").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: fluvial_transpot_sediment"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT));
    }

    private static MethodHandle diffusion() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("hillslopeDiffusion"), Arena.global());
        MemorySegment symbol = lookup.find("hillslopeDiffusion").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: fluvial_transpot_sediment"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT));
    }

    private static MethodHandle compute() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("fluvial_compute_flow_dir"), Arena.global());
        MemorySegment symbol = lookup.find("fluvial_compute_flow_dir").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: fluvial_compute_flow_dir"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.ADDRESS));
    }

    private static MethodHandle descending() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("fluvial_build_descending_order"), Arena.global());
        MemorySegment symbol = lookup.find("fluvial_build_descending_order").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: fluvial_build_descending_order"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_LONG, ValueLayout.JAVA_INT));
    }

    private static MethodHandle flow() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("fluvial_compute_flow_accumulation"), Arena.global());
        MemorySegment symbol = lookup.find("fluvial_compute_flow_accumulation").orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: fluvial_compute_flow_accumulation"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_FLOAT));
    }

    public record SlopeResult(float[] h) {
    }

    public record CarveResult(float[] h, float[] area) {
    }

    public record inBound() {
    }

    public record TranspotResult(float[] h, float[] flux) {
    }

    public record DiffusionResult(float[] h) {
    }

    public record ComputeResult(float[] h, byte[] dir) {
    }

    public record DescendingResult(float[] h, long[] buf, int[] order) {
    }

    public record FlowResult(byte[] flow_dir, int[] order, float[] out) {
    }

    public SlopeResult slopeNative(float[] h, int i, int z, int x, int size) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            return (SlopeResult) MH_LOCAL_MAX_SLOPE.invokeExact(hSeg, i, z, x, size);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running fluvial_local_max_slope via FFI", t);
        }
    }

    public CarveResult carveNative(float[] h, float[] area, byte[] mask, int size, int border) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(FLUVIAL);
            VH_K.set(cfgSeg, 0L, 0.00035f);
            VH_M.set(cfgSeg, 0L, 0.5f);
            VH_N.set(cfgSeg, 0L, 1.0f);
            CAPACITY.set(cfgSeg, 0L, 0.01f);
            CARVE.set(cfgSeg, 0L, 2);
            SETTLE.set(cfgSeg, 0L, 1);
            BORDER.set(cfgSeg, 0L, 1);
            EPS.set(cfgSeg, 0L, 1e-4f);
            SEED.set(cfgSeg, 0L, this.seed);
            MAPSIZE.set(cfgSeg, 0L, this.mapSize);
            MAX_IN.set(cfgSeg, 0L, this.settings.maxIncision);
            MAX_DRAIN.set(cfgSeg, 0L, this.settings.maxDrainage);
            TRANSPOT.set(cfgSeg, 0L, this.settings.transpotCoef);
            DEPOSIT.set(cfgSeg, 0L, this.settings.depositRate);
            DIFFUSION.set(cfgSeg, 0L, this.settings.diffusionD);

            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment areaSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, area);
            MemorySegment maskSeg = (mask != null) ? arena.allocateFrom(ValueLayout.JAVA_BYTE, mask) : MemorySegment.NULL;

            MH_CARVE.invokeExact(cfgSeg, hSeg, areaSeg, maskSeg, size, border);

            return new CarveResult(hSeg.toArray(ValueLayout.JAVA_FLOAT), areaSeg.toArray(ValueLayout.JAVA_FLOAT));
        } catch (Throwable t) {
            throw new RuntimeException("Failed running fluvial_stream_power_carve via FFI", t);
        }
    }

    public TranspotResult transpotNative(float[] h, float[] area, byte[] flowDir, int[] order, int order_len, float[] flux, int size, int border) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment tSeg = arena.allocate(FLUVIAL);

            VH_K.set(tSeg, 0L, 0.00035f);
            VH_M.set(tSeg, 0L, 0.5f);
            VH_N.set(tSeg, 0L, 1.0f);
            MAX_IN.set(tSeg, 0L, settings.maxIncision);
            MAX_DRAIN.set(tSeg, 0L, settings.maxDrainage);
            TRANSPOT.set(tSeg, 0L, settings.transpotCoef);
            DEPOSIT.set(tSeg, 0L, settings.depositRate);
            CAPACITY.set(tSeg, 0L, 0.01f);
            DIFFUSION.set(tSeg, 0L, settings.diffusionD);
            CARVE.set(tSeg, 0L, 2);
            SETTLE.set(tSeg, 0L, 1);
            BORDER.set(tSeg, 0L, 1);
            EPS.set(tSeg, 0L, 1e-4f);
            SEED.set(tSeg, 0L, seed);
            MAPSIZE.set(tSeg, 0L, mapSize);

            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment areaSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, area);
            MemorySegment dirSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, flowDir);
            MemorySegment orderSeg = arena.allocateFrom(ValueLayout.JAVA_INT, order);
            MemorySegment fluxSeg = arena.allocate(ValueLayout.JAVA_FLOAT, (long) size * size);

            MH_TRANSPOT_SEDIMENT.invokeExact(tSeg, hSeg, areaSeg, dirSeg, orderSeg, order.length, fluxSeg, size, border);
            return new TranspotResult(hSeg.toArray(ValueLayout.JAVA_FLOAT), fluxSeg.toArray(ValueLayout.JAVA_FLOAT));
        } catch (Throwable t) {
            throw new RuntimeException("Failed running fluvial_stream_power_carve via FFI", t);
        }
    }

    public DiffusionResult diffusionNative(float[] h, int size) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(FLUVIAL);
            VH_K.set(cfgSeg, 0L, 0.00035f);
            VH_M.set(cfgSeg, 0L, 0.5f);
            VH_N.set(cfgSeg, 0L, 1.0f);
            CAPACITY.set(cfgSeg, 0L, 0.01f);
            CARVE.set(cfgSeg, 0L, 2);
            SETTLE.set(cfgSeg, 0L, 1);
            BORDER.set(cfgSeg, 0L, 1);
            EPS.set(cfgSeg, 0L, 1e-4f);
            SEED.set(cfgSeg, 0L, this.seed);
            MAPSIZE.set(cfgSeg, 0L, this.mapSize);
            MAX_IN.set(cfgSeg, 0L, this.settings.maxIncision);
            MAX_DRAIN.set(cfgSeg, 0L, this.settings.maxDrainage);
            TRANSPOT.set(cfgSeg, 0L, this.settings.transpotCoef);
            DEPOSIT.set(cfgSeg, 0L, this.settings.depositRate);
            DIFFUSION.set(cfgSeg, 0L, this.settings.diffusionD);

            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MH_DIFFUSION.invokeExact(cfgSeg, hSeg, size);
            return new DiffusionResult(hSeg.toArray(ValueLayout.JAVA_FLOAT));
        } catch (Throwable t) {
            throw new RuntimeException("Failed running fluvial_hillslope_diffusion via FFI", t);
        }
    }

    public static byte[] computeNative(float[] h, int size, byte[] dir) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment dirSeg = arena.allocate(ValueLayout.JAVA_BYTE, dir.length);

            MH_COMPUTE_FLOW.invokeExact(hSeg, size, dirSeg);

            byte[] out = dirSeg.toArray(ValueLayout.JAVA_BYTE);
            System.arraycopy(out, 0, dir, 0, dir.length);
            return out;
        } catch (Throwable t) {
            throw new RuntimeException("Failed running fluvial_compute_flow_dir via FFI", t);
        }
    }

    public static void buildDescendingOrderNative(float[] h, long[] buf, int[] order) {
        int n = h.length;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment bufSeg = arena.allocate(ValueLayout.JAVA_LONG, n);
            MemorySegment orderSeg = arena.allocate(ValueLayout.JAVA_INT, n);

            MH_DESCENDING.invokeExact(hSeg, n, bufSeg, orderSeg);

            System.arraycopy(bufSeg.toArray(ValueLayout.JAVA_LONG), 0, buf, 0, n);
            System.arraycopy(orderSeg.toArray(ValueLayout.JAVA_INT), 0, order, 0, n);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running fluvial_build_descending_order via FFI", t);
        }
    }

    public static void computeFlowAccumulationNative(byte[] flowDir, int[] order, int size, float[] out) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment dirSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, flowDir);
            MemorySegment orderSeg = arena.allocateFrom(ValueLayout.JAVA_INT, order);
            MemorySegment outSeg = arena.allocate(ValueLayout.JAVA_FLOAT, out.length);

            MH_FLOW.invokeExact(dirSeg, orderSeg, order.length, size, outSeg);

            float[] result = outSeg.toArray(ValueLayout.JAVA_FLOAT);
            System.arraycopy(result, 0, out, 0, out.length);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running fluvial_compute_flow_accumulation via FFI", t);
        }
    }

    public void apply(Tile tile, int regionX, int regionZ, int iterationsPerChunk) {
        Size size = tile.getBlockSize();
        int total = size.total();
        if (total <= 24) return;

        Cell[] cells = tile.getBacking();
    }

    private void writeBack(Cell[] cells, float[] h, float[] hOrig, int size) {
        for (int z = 1; z < size - 1; z++) {
            int row = z * size;
            for (int x = 1; x < size - 1; x++) {
                int i = row + x;
                Cell cell = cells[i];
                if (cell.erosionMask) continue;
                float delta = h[i] - hOrig[i];
                if (Math.abs(delta) < 1e-4f) continue;
                if (delta < 0f) {
                    float change = this.modifier.modify(cell, -delta);
                    cell.height -= change;
                    cell.localErosion -= change;
                    cell.localErosion2 += 0.1f;
                } else {
                    float change = this.modifier.modify(cell, delta);
                    cell.height += change;
                    cell.sediment += change;
                    cell.sediment2 += 0.1f;
                }
            }
        }
    }

    private static class Factory implements IntFunction<Fluvial> {
        private static final int SEED_OFFSET = 12768;
        private final int seed;
        private final Modifier modifier;
        private final ErosionSettings.Fluvial settings;

        private Factory(int seed, ErosionSettings filters, Levels levels) {
            this.seed = seed + SEED_OFFSET;
            this.settings = filters.fluvial.copy();
            this.modifier = Modifier.range(levels.ground, levels.ground(15));
        }

        @Override
        public Fluvial apply(int size) {
            return new Fluvial(this.seed, size, this.settings, this.modifier);
        }
    }
}
