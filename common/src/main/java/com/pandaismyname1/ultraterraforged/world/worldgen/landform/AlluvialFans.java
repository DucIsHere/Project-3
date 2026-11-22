package com.pandaismyname1.ultraterraforged.world.worldgen.landform;

import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.VarHandle;
import java.util.List;
import java.util.Set;

import com.pandaismyname1.ultraterraforged.data.preset.settings.LandformSettings;
import com.pandaismyname1.ultraterraforged.world.worldgen.biome.type.BiomeType;
import com.pandaismyname1.ultraterraforged.world.worldgen.cell.Cell;
import com.pandaismyname1.ultraterraforged.world.worldgen.heightmap.Heightmap;
import com.pandaismyname1.ultraterraforged.world.worldgen.heightmap.Levels;
import com.pandaismyname1.ultraterraforged.world.worldgen.noise.NoiseUtil;
import com.pandaismyname1.ultraterraforged.world.worldgen.noise.module.Noise;
import com.pandaismyname1.ultraterraforged.world.worldgen.terrain.TerrainType;

public class AlluvialFans implements Landform {
	private static final float GRID = 256.0F;
	private static final float MIN_RADIUS = 80.0F;
	private static final float MAX_RADIUS = 150.0F;
	private static final float SEARCH = 56.0F;
	private static final float STEP = 8.0F;
	private static final float MIN_RISE = 18.0F;
	private static final float APEX_RISE = 3.0F;
	private static final float APEX_HEIGHT = 6.0F;
	private static final Set<BiomeType> DRY = Set.of(BiomeType.DESERT, BiomeType.SAVANNA, BiomeType.STEPPE, BiomeType.COLD_STEPPE);
	private static final float WET_SHARE = 0.25F;

	// 1. Định nghĩa MemoryLayout khớp 100% với struct bên C
	public static final StructLayout FAN_LAYOUT = MemoryLayout.structLayout(
			ValueLayout.JAVA_FLOAT.withName("x"),
			ValueLayout.JAVA_FLOAT.withName("z"),
			ValueLayout.JAVA_FLOAT.withName("dirX"),
			ValueLayout.JAVA_FLOAT.withName("dirZ"),
			ValueLayout.JAVA_FLOAT.withName("radius"),
			ValueLayout.JAVA_FLOAT.withName("apex"),
			ValueLayout.JAVA_FLOAT.withName("toe"),
			ValueLayout.JAVA_INT.withName("valid")
	);

	public static final StructLayout CELL_DATA_LAYOUT = MemoryLayout.structLayout(
			ValueLayout.JAVA_FLOAT.withName("x"),
			ValueLayout.JAVA_FLOAT.withName("z"),
			ValueLayout.JAVA_FLOAT.withName("groundHeight"),
			ValueLayout.JAVA_FLOAT.withName("riverDistance"),
			ValueLayout.JAVA_INT.withName("skip"),
			ValueLayout.JAVA_FLOAT.withName("outDeposit"),
			ValueLayout.JAVA_INT.withName("outIsAlluvialFan")
	);

	public static final StructLayout BATCH_CTX_LAYOUT = MemoryLayout.structLayout(
			ValueLayout.JAVA_INT.withName("seed"),
			ValueLayout.JAVA_FLOAT.withName("density"),
			ValueLayout.JAVA_FLOAT.withName("size"),
			ValueLayout.JAVA_FLOAT.withName("levelsUnit"),
			ValueLayout.JAVA_FLOAT.withName("worldHeight"),
			MemoryLayout.paddingLayout(4), // Alignment padding cho con trỏ 64-bit
			ValueLayout.ADDRESS.withName("cells"),
			ValueLayout.ADDRESS.withName("cachedFans"),
			ValueLayout.JAVA_LONG.withName("fanCount")
	);

	// VarHandles để đọc/ghi nhanh
	private static final VarHandle VH_CELL_X = CELL_DATA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("x"));
	private static final VarHandle VH_CELL_Z = CELL_DATA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("z"));
	private static final VarHandle VH_CELL_HEIGHT = CELL_DATA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("groundHeight"));
	private static final VarHandle VH_CELL_RIVER = CELL_DATA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("riverDistance"));
	private static final VarHandle VH_CELL_SKIP = CELL_DATA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("skip"));
	private static final VarHandle VH_OUT_DEPOSIT = CELL_DATA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("outDeposit"));
	private static final VarHandle VH_OUT_IS_FAN = CELL_DATA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("outIsAlluvialFan"));

	// 2. FFM Linker & Native Handles
	private static final MethodHandle MH_POOL_MAKE;
	private static final MethodHandle MH_PROCESS_BATCH;
	private static final MemorySegment NATIVE_POOL;

	static {
		// Nạp thư viện C đã biên dịch (ví dụ: ultraterraforged_native.dll / .so)
		// System.loadLibrary("ultraterraforged_native");
		Linker linker = Linker.nativeLinker();
		SymbolLookup lookup = SymbolLookup.loaderLookup();

		MH_POOL_MAKE = linker.downcallHandle(
				lookup.find("pool_make").orElseThrow(),
				FunctionDescriptor.of(ValueLayout.ADDRESS)
		);

		MH_PROCESS_BATCH = linker.downcallHandle(
				lookup.find("process_alluvial_fans_batch").orElseThrow(),
				FunctionDescriptor.ofVoid(ValueLayout.ADDRESS, ValueLayout.ADDRESS, ValueLayout.JAVA_LONG)
		);

		try {
			// Khởi tạo ThreadPool phía C một lần duy nhất
			NATIVE_POOL = (MemorySegment) MH_POOL_MAKE.invokeExact();
		} catch (Throwable e) {
			throw new RuntimeException("Không thể khởi tạo C ThreadPool", e);
		}
	}

	// Class thay thế Record Fan
	public static class Fan {
		public final float x, z, dirX, dirZ, radius, apex, toe;
		public final boolean valid;

		public Fan(float x, float z, float dirX, float dirZ, float radius, float apex, float toe, boolean valid) {
			this.x = x; this.z = z; this.dirX = dirX; this.dirZ = dirZ;
			this.radius = radius; this.apex = apex; this.toe = toe; this.valid = valid;
		}
	}

	private static final Fan ABSENT = new Fan(0, 0, 0, 0, 0, 0, 0, false);

	private final int seed;
	private final float density;
	private final float size;
	private final Levels levels;
	private final SiteCache<Fan> fans;

	public AlluvialFans(int seed, float density, float size, Levels levels, SiteCache<Fan> fans) {
		this.seed = seed;
		this.density = density;
		this.size = size;
		this.levels = levels;
		this.fans = fans;
	}

	public static AlluvialFans make(int seed, LandformSettings.AlluvialFans settings, Levels levels) {
		return new AlluvialFans(seed, NoiseUtil.clamp(settings.density, 0.0F, 1.0F), Math.max(0.1F, settings.size), levels, SiteCache.make());
	}

	/**
	 * Hàm xử lý theo lô (Batch) bằng C ThreadPool + FFM, sau đó cập nhật ngược lại vào danh sách Cell của Java
	 */
	public void applyBatch(Cell[] cells, float[] xs, float[] zs, List<Fan> activeFans) {
		int count = cells.length;
		if (count == 0 || activeFans.isEmpty()) return;

		try (Arena arena = Arena.ofConfined()) {
			// Cấp phát mảng CellComputeData và FanStruct trên bộ nhớ Off-heap
			MemorySegment cellArraySeg = arena.allocate(CELL_DATA_LAYOUT, count);
			MemorySegment fanArraySeg = arena.allocate(FAN_LAYOUT, activeFans.size());
			MemorySegment batchCtxSeg = arena.allocate(BATCH_CTX_LAYOUT);

			// Đổ dữ liệu từ Java Cell vào Off-heap Memory
			for (int i = 0; i < count; i++) {
				Cell c = cells[i];
				long offset = i * CELL_DATA_LAYOUT.byteSize();
				boolean skip = c.terrain.isSubmerged() || c.terrain.isRiver() || c.terrain.isLake()
						|| c.terrain.isWetland() || c.terrain.isVolcano();

				VH_CELL_X.set(cellArraySeg, offset, xs[i]);
				VH_CELL_Z.set(cellArraySeg, offset, zs[i]);
				VH_CELL_HEIGHT.set(cellArraySeg, offset, c.height);
				VH_CELL_RIVER.set(cellArraySeg, offset, c.riverDistance);
				VH_CELL_SKIP.set(cellArraySeg, offset, skip ? 1 : 0);
			}

			// Đổ dữ liệu Fans vào Off-heap Memory
			for (int i = 0; i < activeFans.size(); i++) {
				Fan f = activeFans.get(i);
				long offset = i * FAN_LAYOUT.byteSize();
				fanArraySeg.set(ValueLayout.JAVA_FLOAT, offset, f.x);
				fanArraySeg.set(ValueLayout.JAVA_FLOAT, offset + 4, f.z);
				fanArraySeg.set(ValueLayout.JAVA_FLOAT, offset + 8, f.dirX);
				fanArraySeg.set(ValueLayout.JAVA_FLOAT, offset + 12, f.dirZ);
				fanArraySeg.set(ValueLayout.JAVA_FLOAT, offset + 16, f.radius);
				fanArraySeg.set(ValueLayout.JAVA_FLOAT, offset + 20, f.apex);
				fanArraySeg.set(ValueLayout.JAVA_FLOAT, offset + 24, f.toe);
				fanArraySeg.set(ValueLayout.JAVA_INT, offset + 28, f.valid ? 1 : 0);
			}

			// Thiết lập AlluvialBatchContext
			batchCtxSeg.set(ValueLayout.JAVA_INT, 0, this.seed);
			batchCtxSeg.set(ValueLayout.JAVA_FLOAT, 4, this.density);
			batchCtxSeg.set(ValueLayout.JAVA_FLOAT, 8, this.size);
			batchCtxSeg.set(ValueLayout.JAVA_FLOAT, 12, this.levels.unit);
			batchCtxSeg.set(ValueLayout.JAVA_FLOAT, 16, this.levels.worldHeight);
			batchCtxSeg.set(ValueLayout.ADDRESS, 24, cellArraySeg);
			batchCtxSeg.set(ValueLayout.ADDRESS, 32, fanArraySeg);
			batchCtxSeg.set(ValueLayout.JAVA_LONG, 40, (long) activeFans.size());

			// GỌI SANG C: ThreadPool.c sẽ chia mảng này cho đa luồng (P-core/E-core) tính toán!
			MH_PROCESS_BATCH.invokeExact(NATIVE_POOL, batchCtxSeg, (long) count);

			// Đọc kết quả từ C bắn ngược về và cập nhật vào Java Cell
			for (int i = 0; i < count; i++) {
				long offset = i * CELL_DATA_LAYOUT.byteSize();
				float deposit = (float) VH_OUT_DEPOSIT.get(cellArraySeg, offset);
				int isFan = (int) VH_OUT_IS_FAN.get(cellArraySeg, offset);

				if (deposit > 0.0F) {
					Cell c = cells[i];
					if (isFan == 1) {
						c.terrain = TerrainType.ALLUVIAL_FAN;
					}
					c.height += deposit;
					c.erosionMask = true;
				}
			}
		} catch (Throwable t) {
			throw new RuntimeException("Lỗi khi gọi FFM C ThreadPool", t);
		}
	}

	@Override
	public void apply(Cell cell, float x, float z, Heightmap heightmap) {
		// Lấy các Fan xung quanh từ Heightmap Java (vì Heightmap nằm bên Java)
		int gridX = NoiseUtil.floor(x / GRID);
		int gridZ = NoiseUtil.floor(z / GRID);
		int range = (int) Math.ceil((MAX_RADIUS * this.size + SEARCH) / GRID);

		java.util.ArrayList<Fan> localFans = new java.util.ArrayList<>();
		for (int gx = gridX - range; gx <= gridX + range; gx++) {
			for (int gz = gridZ - range; gz <= gridZ + range; gz++) {
				if (Landform.random(this.seed, gx, gz, 0) < this.density) {
					Fan fan = this.fans.get(gx, gz, (fx, fz) -> this.find(fx, fz, heightmap));
					if (fan != ABSENT) localFans.add(fan);
				}
			}
		}

		// Gọi xử lý qua C (hoặc gom nhiều cell trong 1 chunk gọi applyBatch một lần để đạt tốc độ tối đa)
		applyBatch(new Cell[]{cell}, new float[]{x}, new float[]{z}, localFans);
	}

	// Hàm find() giữ ở Java vì cần sampleTerrain() và sampleGround() trực tiếp từ Heightmap Java
	private Fan find(int gridX, int gridZ, Heightmap heightmap) {
		float margin = 32.0F;
		float free = GRID - margin * 2.0F;
		float x = gridX * GRID + margin + Landform.random(this.seed, gridX, gridZ, 1) * free;
		float z = gridZ * GRID + margin + Landform.random(this.seed, gridX, gridZ, 2) * free;
		Cell spot = heightmap.sampleTerrain(x, z);

		if (!DRY.contains(spot.biomeType) && Landform.random(this.seed, gridX, gridZ, 3) >= WET_SHARE) return ABSENT;
		if (!Landform.isRollingLand(spot.terrain) || spot.riverDistance < 0.4F || spot.height < this.levels.water(3)) return ABSENT;

		float ground = spot.height;
		float bestRise = 0.0F, upX = 0.0F, upZ = 0.0F;
		for (int i = 0; i < 8; i++) {
			double angle = i * Math.PI / 4.0D;
			float cos = (float) Math.cos(angle);
			float sin = (float) Math.sin(angle);
			float rise = heightmap.sampleGround(x + cos * SEARCH, z + sin * SEARCH).height - ground;
			if (rise > bestRise) {
				bestRise = rise; upX = cos; upZ = sin;
			}
		}
		if (bestRise * this.levels.worldHeight < MIN_RISE) return ABSENT;

		float behind = heightmap.sampleGround(x - upX * SEARCH, z - upZ * SEARCH).height - ground;
		if (behind * this.levels.worldHeight > 4.0F || behind * this.levels.worldHeight < -12.0F) return ABSENT;

		float apexX = x, apexZ = z, apexGround = ground;
		for (float d = STEP; d <= SEARCH; d += STEP) {
			float height = heightmap.sampleGround(x + upX * d, z + upZ * d).height;
			if ((height - apexGround) * this.levels.worldHeight > APEX_RISE) break;
			apexX = x + upX * d; apexZ = z + upZ * d; apexGround = height;
		}
		float radius = NoiseUtil.lerp(MIN_RADIUS, MAX_RADIUS, Landform.random(this.seed, gridX, gridZ, 4)) * this.size;
		float toe = Math.min(ground, heightmap.sampleGround(apexX - upX * radius, apexZ - upZ * radius).height);
		float apex = Math.max(apexGround + APEX_HEIGHT * this.levels.unit, heightmap.sampleGround(apexX + upX * 28.0F, apexZ + upZ * 28.0F).height);
		if ((apex - toe) * this.levels.worldHeight < 6.0F || toe < this.levels.water(2)) return ABSENT;

		return new Fan(apexX, apexZ, -upX, -upZ, radius, apex, toe, true);
	}

	@Override
	public Landform mapNoise(Noise.Visitor visitor) {
		return this;
	}
}