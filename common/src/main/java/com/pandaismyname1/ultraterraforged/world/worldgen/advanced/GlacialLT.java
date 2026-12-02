package com.pandaismyname1.ultraterraforged.world.worldgen.advanced;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.StructLayout;
import java.lang.foreign.SymbolLookup;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.VarHandle;
import java.util.function.IntFunction;

import com.pandaismyname1.ultraterraforged.world.worldgen.GeneratorContext;
import com.pandaismyname1.ultraterraforged.world.worldgen.cell.Cell;
import com.pandaismyname1.ultraterraforged.world.worldgen.heightmap.Levels;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Size;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Tile;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.filter.Filter;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.filter.Modifier;

public class GlacialLT implements Filter {

    private static final StructLayout GLACIAL_LT = MemoryLayout.structLayout(
            ValueLayout.JAVA_FLOAT.withName("RHO_ICE"),
            ValueLayout.JAVA_FLOAT.withName("GRAVITY"),
            ValueLayout.JAVA_FLOAT.withName("SLIDING_CS"),
            ValueLayout.JAVA_FLOAT.withName("ICE_H_COEF"),
            ValueLayout.JAVA_FLOAT.withName("MAX_ICE_THICK"),
            ValueLayout.JAVA_FLOAT.withName("EROSION_KG"),
            ValueLayout.JAVA_FLOAT.withName("DISCHARGE_KQ"),
            ValueLayout.JAVA_FLOAT.withName("STREAM_KG"),
            ValueLayout.JAVA_FLOAT.withName("STREAM_M"),
            ValueLayout.JAVA_FLOAT.withName("STREAM_N"),
            ValueLayout.JAVA_FLOAT.withName("TRANSPORT_KT"),
            ValueLayout.JAVA_FLOAT.withName("MIN_CAPACITY"),
            ValueLayout.JAVA_FLOAT.withName("DEPOSIT_KD"),
            ValueLayout.JAVA_FLOAT.withName("LATERAL_KLAT"),
            ValueLayout.JAVA_FLOAT.withName("VALLEY_DV"),
            ValueLayout.JAVA_FLOAT.withName("OVERDEEP_KOD"),
            ValueLayout.JAVA_FLOAT.withName("MAX_OVERDEEPEN"),
            ValueLayout.JAVA_INT.withName("CARVE_ITERS"),
            ValueLayout.JAVA_INT.withName("SETTLE_ITERS"),
            ValueLayout.JAVA_FLOAT.withName("MAX_INCISION"),
            ValueLayout.JAVA_FLOAT.withName("MIN_DRAINAGE"),
            ValueLayout.JAVA_INT.withName("BORDER_MARGIN"),
            ValueLayout.JAVA_FLOAT.withName("MASK_FALLOFF"),
            ValueLayout.JAVA_FLOAT.withName("EPS"),
            ValueLayout.JAVA_INT.withName("seed"),
            ValueLayout.JAVA_INT.withName("mapSize"),
            ValueLayout.JAVA_FLOAT.withName("ela")
    );

    private static final VarHandle VH_RHO_ICE        = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("RHO_ICE"));
    private static final VarHandle VH_GRAVITY        = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("GRAVITY"));
    private static final VarHandle VH_SLIDING_CS     = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("SLIDING_CS"));
    private static final VarHandle VH_ICE_H_COEF     = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("ICE_H_COEF"));
    private static final VarHandle VH_MAX_ICE_THICK  = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("MAX_ICE_THICK"));
    private static final VarHandle VH_EROSION_KG     = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("EROSION_KG"));
    private static final VarHandle VH_DISCHARGE_KQ   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("DISCHARGE_KQ"));
    private static final VarHandle VH_STREAM_KG      = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("STREAM_KG"));
    private static final VarHandle VH_STREAM_M       = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("STREAM_M"));
    private static final VarHandle VH_STREAM_N       = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("STREAM_N"));
    private static final VarHandle VH_TRANSPORT_KT   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("TRANSPORT_KT"));
    private static final VarHandle VH_MIN_CAPACITY   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("MIN_CAPACITY"));
    private static final VarHandle VH_DEPOSIT_KD     = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("DEPOSIT_KD"));
    private static final VarHandle VH_LATERAL_KLAT   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("LATERAL_KLAT"));
    private static final VarHandle VH_VALLEY_DV      = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("VALLEY_DV"));
    private static final VarHandle VH_OVERDEEP_KOD   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("OVERDEEP_KOD"));
    private static final VarHandle VH_MAX_OVERDEEPEN = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("MAX_OVERDEEPEN"));
    private static final VarHandle VH_CARVE_ITERS    = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("CARVE_ITERS"));
    private static final VarHandle VH_SETTLE_ITERS   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("SETTLE_ITERS"));
    private static final VarHandle VH_MAX_INCISION   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("MAX_INCISION"));
    private static final VarHandle VH_MIN_DRAINAGE   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("MIN_DRAINAGE"));
    private static final VarHandle VH_BORDER_MARGIN  = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("BORDER_MARGIN"));
    private static final VarHandle VH_MASK_FALLOFF   = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("MASK_FALLOFF"));
    private static final VarHandle VH_EPS            = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("EPS"));
    private static final VarHandle VH_SEED           = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("seed"));
    private static final VarHandle VH_MAP_SIZE       = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("mapSize"));
    private static final VarHandle VH_ELA            = GLACIAL_LT.varHandle(MemoryLayout.PathElement.groupElement("ela"));

    private static final MethodHandle MH_APPLY             = applyHandle();
    private static final MethodHandle MH_COMPUTE_MASK      = maskHandle();
    private static final MethodHandle MH_COMPUTE_FLOW_DIR  = flowDirHandle();
    private static final MethodHandle MH_DESCENDING_ORDER  = descendingOrderHandle();
    private static final MethodHandle MH_FLOW_ACCUMULATION = flowAccumHandle();
    private static final MethodHandle MH_ICE_MODEL         = iceModelHandle();
    private static final MethodHandle MH_CARVE             = carveHandle();
    private static final MethodHandle MH_TRANSPORT         = transportHandle();
    private static final MethodHandle MH_VALLEY_SMOOTH     = valleySmoothHandle();

    private final int seed;
    private final int mapSize;
    private final float ela;
    private final Modifier modifier;

    public GlacialLT(int seed, int mapSize, float ela, Modifier modifier) {
        this.seed = seed;
        this.mapSize = mapSize;
        this.ela = ela;
        this.modifier = modifier;
    }

    public int getMapSize() {
        return this.mapSize;
    }

    private static MethodHandle applyHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_apply")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_apply"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS,
                ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT
        ));
    }

    private static MethodHandle maskHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_compute_mask")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_compute_mask"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.ADDRESS
        ));
    }

    private static MethodHandle flowDirHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_compute_flow_dir")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_compute_flow_dir"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.ADDRESS
        ));
    }

    private static MethodHandle descendingOrderHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_build_descending_order")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_build_descending_order"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.ADDRESS
        ));
    }

    private static MethodHandle flowAccumHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_compute_flow_accumulation")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_compute_flow_accumulation"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.ADDRESS
        ));
    }

    private static MethodHandle iceModelHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_compute_ice_model")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_compute_ice_model"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS,
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.ADDRESS,
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS
        ));
    }

    private static MethodHandle carveHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_carve")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_carve"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS,
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT, ValueLayout.JAVA_INT
        ));
    }

    private static MethodHandle transportHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_transport")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_transport"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS,
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS,
                ValueLayout.JAVA_INT, ValueLayout.JAVA_INT, ValueLayout.ADDRESS, ValueLayout.ADDRESS,
                ValueLayout.ADDRESS, ValueLayout.ADDRESS
        ));
    }

    private static MethodHandle valleySmoothHandle() {
        Linker linker = Linker.nativeLinker();
        SymbolLookup lookup = SymbolLookup.libraryLookup(System.mapLibraryName("glacial_lt"), Arena.global());
        MemorySegment symbol = lookup.find("glacial_lt_valley_smooth")
                .orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: glacial_lt_valley_smooth"));
        return linker.downcallHandle(symbol, FunctionDescriptor.ofVoid(
                ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_INT
        ));
    }

    private void writeConfig(MemorySegment cfgSeg) {
        VH_RHO_ICE.set(cfgSeg, 0L, 917.0f);
        VH_GRAVITY.set(cfgSeg, 0L, 9.81f);
        VH_SLIDING_CS.set(cfgSeg, 0L, 1.0e-2f);
        VH_ICE_H_COEF.set(cfgSeg, 0L, 0.8f);
        VH_MAX_ICE_THICK.set(cfgSeg, 0L, 80.0f);
        VH_EROSION_KG.set(cfgSeg, 0L, 2.0f);
        VH_DISCHARGE_KQ.set(cfgSeg, 0L, 1.0f);
        VH_STREAM_KG.set(cfgSeg, 0L, 0.0005f);
        VH_STREAM_M.set(cfgSeg, 0L, 0.5f);
        VH_STREAM_N.set(cfgSeg, 0L, 1.0f);
        VH_TRANSPORT_KT.set(cfgSeg, 0L, 0.6f);
        VH_MIN_CAPACITY.set(cfgSeg, 0L, 0.01f);
        VH_DEPOSIT_KD.set(cfgSeg, 0L, 0.35f);
        VH_LATERAL_KLAT.set(cfgSeg, 0L, 0.30f);
        VH_VALLEY_DV.set(cfgSeg, 0L, 0.12f);
        VH_OVERDEEP_KOD.set(cfgSeg, 0L, 0.00015f);
        VH_MAX_OVERDEEPEN.set(cfgSeg, 0L, 2.5f);
        VH_CARVE_ITERS.set(cfgSeg, 0L, 3);
        VH_SETTLE_ITERS.set(cfgSeg, 0L, 2);
        VH_MAX_INCISION.set(cfgSeg, 0L, 6.0f);
        VH_MIN_DRAINAGE.set(cfgSeg, 0L, 24.0f);
        VH_BORDER_MARGIN.set(cfgSeg, 0L, 1);
        VH_MASK_FALLOFF.set(cfgSeg, 0L, 15.0f);
        VH_EPS.set(cfgSeg, 0L, 1e-4f);
        VH_SEED.set(cfgSeg, 0L, this.seed);
        VH_MAP_SIZE.set(cfgSeg, 0L, this.mapSize);
        VH_ELA.set(cfgSeg, 0L, this.ela);
    }

    public record CarveResult(float[] h, float[] erosionTrack) {
    }

    public record TransportResult(float[] h, float[] flux, float[] depositBuf, float[] erosionBuf, float[] erosionTrack) {
    }

    public record IceModelResult(float[] iceThick, float[] tauB, float[] uSliding, float[] aIce) {
    }

    public float[] computeMaskNative(float[] h) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(GLACIAL_LT);
            writeConfig(cfgSeg);
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment maskSeg = arena.allocate(ValueLayout.JAVA_FLOAT, h.length);
            MH_COMPUTE_MASK.invokeExact(cfgSeg, hSeg, h.length, maskSeg);
            return maskSeg.toArray(ValueLayout.JAVA_FLOAT);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_compute_mask via FFI", t);
        }
    }

    public static void computeFlowDirNative(float[] h, int size, byte[] dir) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment dirSeg = arena.allocate(ValueLayout.JAVA_BYTE, dir.length);
            MH_COMPUTE_FLOW_DIR.invokeExact(hSeg, size, dirSeg);
            System.arraycopy(dirSeg.toArray(ValueLayout.JAVA_BYTE), 0, dir, 0, dir.length);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_compute_flow_dir via FFI", t);
        }
    }

    public static void buildDescendingOrderNative(float[] h, long[] buf, int[] order) {
        int n = h.length;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment bufSeg = arena.allocate(ValueLayout.JAVA_LONG, n);
            MemorySegment orderSeg = arena.allocate(ValueLayout.JAVA_INT, n);
            MH_DESCENDING_ORDER.invokeExact(hSeg, n, bufSeg, orderSeg);
            System.arraycopy(bufSeg.toArray(ValueLayout.JAVA_LONG), 0, buf, 0, n);
            System.arraycopy(orderSeg.toArray(ValueLayout.JAVA_INT), 0, order, 0, n);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_build_descending_order via FFI", t);
        }
    }

    public static void computeFlowAccumulationNative(byte[] flowDir, int[] order, int size, float[] out) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment dirSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, flowDir);
            MemorySegment orderSeg = arena.allocateFrom(ValueLayout.JAVA_INT, order);
            MemorySegment outSeg = arena.allocate(ValueLayout.JAVA_FLOAT, out.length);
            MH_FLOW_ACCUMULATION.invokeExact(dirSeg, orderSeg, size, outSeg);
            System.arraycopy(outSeg.toArray(ValueLayout.JAVA_FLOAT), 0, out, 0, out.length);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_compute_flow_accumulation via FFI", t);
        }
    }

    public IceModelResult computeIceModelNative(float[] h, float[] area, float[] mask, byte[] flowDir, int[] order, int size) {
        int n = size * size;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(GLACIAL_LT);
            writeConfig(cfgSeg);
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment areaSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, area);
            MemorySegment maskSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, mask);
            MemorySegment dirSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, flowDir);
            MemorySegment orderSeg = arena.allocateFrom(ValueLayout.JAVA_INT, order);
            MemorySegment iceThickSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MemorySegment tauBSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MemorySegment uSlidingSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MemorySegment aIceSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MH_ICE_MODEL.invokeExact(cfgSeg, hSeg, areaSeg, maskSeg, dirSeg, orderSeg, size,
                    iceThickSeg, tauBSeg, uSlidingSeg, aIceSeg);
            return new IceModelResult(
                    iceThickSeg.toArray(ValueLayout.JAVA_FLOAT),
                    tauBSeg.toArray(ValueLayout.JAVA_FLOAT),
                    uSlidingSeg.toArray(ValueLayout.JAVA_FLOAT),
                    aIceSeg.toArray(ValueLayout.JAVA_FLOAT)
            );
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_compute_ice_model via FFI", t);
        }
    }

    public CarveResult glacialCarveNative(float[] h, float[] aIce, float[] uSliding, float[] mask,
                                          float[] erosionTrack, byte[] prot, int size, int border) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(GLACIAL_LT);
            writeConfig(cfgSeg);
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment aIceSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, aIce);
            MemorySegment uSlidingSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, uSliding);
            MemorySegment maskSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, mask);
            MemorySegment trackSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, erosionTrack);
            MemorySegment protSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, prot);
            MH_CARVE.invokeExact(cfgSeg, hSeg, aIceSeg, uSlidingSeg, maskSeg, trackSeg, protSeg, size, border);
            return new CarveResult(
                    hSeg.toArray(ValueLayout.JAVA_FLOAT),
                    trackSeg.toArray(ValueLayout.JAVA_FLOAT)
            );
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_carve via FFI", t);
        }
    }

    public TransportResult glacialTransportNative(float[] h, float[] aIce, float[] uSliding, float[] mask,
                                                  byte[] flowDir, int[] order, byte[] prot, int size,
                                                  int border, float[] erosionTrack) {
        int n = size * size;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(GLACIAL_LT);
            writeConfig(cfgSeg);
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment aIceSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, aIce);
            MemorySegment uSlidingSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, uSliding);
            MemorySegment maskSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, mask);
            MemorySegment dirSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, flowDir);
            MemorySegment orderSeg = arena.allocateFrom(ValueLayout.JAVA_INT, order);
            MemorySegment protSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, prot);
            MemorySegment fluxSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MemorySegment depositSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MemorySegment erosionSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MemorySegment trackSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, erosionTrack);
            MH_TRANSPORT.invokeExact(cfgSeg, hSeg, aIceSeg, uSlidingSeg, maskSeg, dirSeg, orderSeg, protSeg,
                    size, border, fluxSeg, depositSeg, erosionSeg, trackSeg);
            return new TransportResult(
                    hSeg.toArray(ValueLayout.JAVA_FLOAT),
                    fluxSeg.toArray(ValueLayout.JAVA_FLOAT),
                    depositSeg.toArray(ValueLayout.JAVA_FLOAT),
                    erosionSeg.toArray(ValueLayout.JAVA_FLOAT),
                    trackSeg.toArray(ValueLayout.JAVA_FLOAT)
            );
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_transport via FFI", t);
        }
    }

    public float[] glacialValleySmoothNative(float[] h, float[] mask, byte[] prot, int size) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(GLACIAL_LT);
            writeConfig(cfgSeg);
            MemorySegment hSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, h);
            MemorySegment maskSeg = arena.allocateFrom(ValueLayout.JAVA_FLOAT, mask);
            MemorySegment protSeg = arena.allocateFrom(ValueLayout.JAVA_BYTE, prot);
            MH_VALLEY_SMOOTH.invokeExact(cfgSeg, hSeg, maskSeg, protSeg, size);
            return hSeg.toArray(ValueLayout.JAVA_FLOAT);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_valley_smooth via FFI", t);
        }
    }

    @Override
    public void apply(Tile tile, int regionX, int regionZ, int iterationsPerChunk) {
        Size size = tile.getBlockSize();
        int total = size.total();
        if (total <= 24) return;

        Cell[] cells = tile.getBacking();
        int n = total * total;
        float[] hOrig = new float[n];

        try (Arena arena = Arena.ofConfined()) {
            MemorySegment cfgSeg = arena.allocate(GLACIAL_LT);
            writeConfig(cfgSeg);
            MemorySegment hSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);
            MemorySegment maskSeg = arena.allocate(ValueLayout.JAVA_BYTE, n);
            MemorySegment deltaSeg = arena.allocate(ValueLayout.JAVA_FLOAT, n);

            for (int i = 0; i < n; i++) {
                Cell cell = cells[i];
                float hi = cell.height;
                hOrig[i] = hi;
                hSeg.setAtIndex(ValueLayout.JAVA_FLOAT, i, hi);
                maskSeg.setAtIndex(ValueLayout.JAVA_BYTE, i, cell.erosionMask ? (byte) 1 : (byte) 0);
            }

            MH_APPLY.invokeExact(cfgSeg, hSeg, maskSeg, deltaSeg, total, size.border(), iterationsPerChunk);
            writeBack(cells, deltaSeg.toArray(ValueLayout.JAVA_FLOAT), hOrig, total);
        } catch (Throwable t) {
            throw new RuntimeException("Failed running glacial_lt_apply via FFI", t);
        }
    }

    private void writeBack(Cell[] cells, float[] deltaArr, float[] hOrig, int size) {
        for (int z = 1; z < size - 1; z++) {
            int row = z * size;
            for (int x = 1; x < size - 1; x++) {
                int i = row + x;
                Cell cell = cells[i];
                if (cell.erosionMask) continue;
                float delta = deltaArr[i];
                if (Math.abs(delta) < 1e-4f) continue;
                if (delta < 0f) {
                    float change = this.modifier != null ? this.modifier.modify(cell, -delta) : -delta;
                    cell.height -= change;
                    cell.localErosion -= change;
                    cell.localErosion2 += 0.1f;
                } else {
                    float change = this.modifier != null ? this.modifier.modify(cell, delta) : delta;
                    cell.height += change;
                    cell.sediment += change;
                    cell.sediment2 += 0.1f;
                }
            }
        }
    }

    private static class Factory implements IntFunction<GlacialLT> {
        private static final int SEED_OFFSET = 51829;
        private static final float ELA_OFFSET = 60f;
        private final int seed;
        private final float ela;
        private final Modifier modifier;

        private Factory(int seed, Levels levels) {
            this.seed = seed + SEED_OFFSET;
            this.ela = levels.ground + ELA_OFFSET;
            this.modifier = Modifier.range(levels.ground, levels.ground(15));
        }

        @Override
        public GlacialLT apply(int size) {
            return new GlacialLT(this.seed, size, this.ela, this.modifier);
        }
    }
}
