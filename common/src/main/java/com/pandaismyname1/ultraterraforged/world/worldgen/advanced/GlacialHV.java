package com.pandaismyname1.ultraterraforged.world.worldgen.advanced;

import com.pandaismyname1.ultraterraforged.data.preset.settings.ErosionSettings;
import com.pandaismyname1.ultraterraforged.world.worldgen.cell.Cell;
import com.pandaismyname1.ultraterraforged.world.worldgen.heightmap.Levels;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Size;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.Tile;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.filter.Filter;
import com.pandaismyname1.ultraterraforged.world.worldgen.tile.filter.Modifier;

import java.lang.foreign.*;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.VarHandle;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;
import java.util.concurrent.*;

public class GlacialHV implements Filter, AutoCloseable {

    public static final long CACHE_LINE = 64L;
    public static final int OP_NONE = 0;
    public static final int OP_GLACIAL_STEP = 1;
    public static final int OP_COPY_OUT = 2;

    public static final int DEFAULT_PWL_SEGMENTS = 64;
    public static final float DEFAULT_PWL_U_MAX = 10.0f;

    public static final int ICE_SOLVER_SOR = 0;
    public static final int ICE_SOLVER_CG = 1;
    public static final int ICE_SOLVER_BICGSTAB = 2;

    public enum SolverKind {
        SOR(0, true, false, false),
        CG(1, false, true, false),
        BICGSTAB(2, false, false, true);

        public final int nativeCode;
        public final boolean useSor;
        public final boolean useCg;
        public final boolean useBicgstab;

        SolverKind(int nativeCode, boolean useSor, boolean useCg, boolean useBicgstab) {
            this.nativeCode = nativeCode;
            this.useSor = useSor;
            this.useCg = useCg;
            this.useBicgstab = useBicgstab;
        }

        public static SolverKind fromNativeCode(int code) {
            return switch (code) {
                case 1 -> CG;
                case 2 -> BICGSTAB;
                default -> SOR;
            };
        }

        public static SolverKind fromExclusiveFlags(boolean useSor, boolean useCg, boolean useBicgstab) {
            int activeCount = (useSor ? 1 : 0) + (useCg ? 1 : 0) + (useBicgstab ? 1 : 0);
            if (activeCount != 1) {
                return SOR;
            }
            if (useCg) return CG;
            if (useBicgstab) return BICGSTAB;
            return SOR;
        }
    }

    // =========================================================================
    // THIẾT LẬP CỐ ĐỊNH (FIXED SETTINGS - HẰNG SỐ VẬT LÝ & THUẬT TOÁN)
    // =========================================================================
    public record FixedSettings(
            float rho,          // Khối lượng riêng của băng (\rho = 910.0f kg/m^3)
            float g,            // Gia tốc trọng trường (g = 9.81f m/s^2)
            float nGlen,        // Số mũ Glen flow law (n = 3.0f)
            float gamma,        // Hệ số tốc độ biến dạng Glen \Gamma = 1.0e-16f
            float mExp,         // Số mũ Weertman sliding m = 1.0f
            float lExp,         // Số mũ xói mòn l = 1.0f
            float lambda,       // Độ rỗng trầm tích Exner \lambda = 0.4f
            float gradEps,      // Ngưỡng gradient tối thiểu = 1.0e-6f
            float degEps,       // Ngưỡng kiểm tra suy biến tensor 2x2 = 1.0e-7f
            float minDelta      // Ngưỡng tối thiểu vùng chuyển tiếp ELA = 1.0e-4f
    ) {
        public static final FixedSettings DEFAULT = new FixedSettings(
                910.0f,
                9.81f,
                3.0f,
                1.0e-16f,
                1.0f,
                1.0f,
                0.4f,
                1.0e-6f,
                1.0e-7f,
                1.0e-4f
        );
    }

    // =========================================================================
    // THIẾT LẬP TÙY CHỈNH (CUSTOM SETTINGS - NGƯỜI DÙNG / PRESET ĐIỀU CHỈNH)
    // =========================================================================
    public record CustomSettings(
            // Mô phỏng & Lưới
            int picardIters,
            int sorIters,
            float dt,
            float omegaSor,
            float dMax,
            float sMax,
            float pEffFloor,
            float dBlend,
            float minIceCutoff,
            float seaLevelY,

            // Cân bằng khối lượng / Khí hậu
            float aDot,
            float mDot,

            // Trượt đáy & Xói mòn
            float cS,
            float kG,
            float kT,

            // PWL Erosion
            boolean pwlEnabled,
            boolean useErosionMatrixMode,
            int pwlNumSegments,
            float pwlUMax,
            boolean pwlClampAboveUMax,
            boolean pwlZeroOnNonPositiveU,

            // Exner SOR
            boolean exnerEnabled,
            boolean useExnerMatrixMode,
            float flowYawRad,

            // ELA Mask
            boolean elaEnabled,
            boolean useElaMatrixMode,
            boolean elaClamp01,
            float zEla,
            float elaDelta,
            float elaMaskScale,
            float elaPhaseYawRad,

            // Lateral & Overdeepening
            boolean lateralEnabled,
            boolean lateralApplyIceMask,
            boolean lateralScaleByDt,
            float kLat,
            float kOd,
            float maxDzPerStep,
            float minBedZ,

            // Ice Flow
            SolverKind iceFlowSolver,
            int iceFlowLinearIters,
            float iceFlowTol,
            float iceFlowMinH,
            float iceFlowMaxH,
            float iceFlowGradSCap
    ) {
        public static final CustomSettings DEFAULT = new CustomSettings(
                4,                  // picardIters
                8,                  // sorIters
                1.0f,               // dt
                1.2f,               // omegaSor
                100.0f,             // dMax
                10.0f,              // sMax
                0.0f,               // pEffFloor
                0.0f,               // dBlend
                0.05f,              // minIceCutoff
                63.0f,              // seaLevelY
                0.5f,               // aDot
                0.2f,               // mDot
                1.0e-3f,            // cS
                1.0e-4f,            // kG
                1.0e-4f,            // kT
                true,               // pwlEnabled
                false,              // useErosionMatrixMode
                DEFAULT_PWL_SEGMENTS,// pwlNumSegments
                DEFAULT_PWL_U_MAX,  // pwlUMax
                true,               // pwlClampAboveUMax
                true,               // pwlZeroOnNonPositiveU
                false,              // exnerEnabled
                false,              // useExnerMatrixMode
                0.0f,               // flowYawRad
                false,              // elaEnabled
                false,              // useElaMatrixMode
                true,               // elaClamp01
                1200.0f,            // zEla
                150.0f,             // elaDelta
                1.0f,               // elaMaskScale
                0.0f,               // elaPhaseYawRad
                false,              // lateralEnabled
                true,               // lateralApplyIceMask
                true,               // lateralScaleByDt
                0.15f,              // kLat
                0.02f,              // kOd
                5.0f,               // maxDzPerStep
                -512.0f,            // minBedZ
                SolverKind.SOR,     // iceFlowSolver
                100,                // iceFlowLinearIters
                1.0e-5f,            // iceFlowTol
                0.0f,               // iceFlowMinH
                1024.0f,            // iceFlowMaxH
                10.0f               // iceFlowGradSCap
        );
    }

    // Record kết hợp duy trì khả năng tương thích 100% với mã nguồn cũ
    public record PhysicConfig(
            CustomSettings custom,
            FixedSettings fixed
    ) {
        // Constructor đầy đủ ban đầu: phân tách trực tiếp sang CustomSettings và FixedSettings
        public PhysicConfig(
                int picardIters,
                int sorIters,
                float dt,
                float omegaSor,
                float dMax,
                float sMax,
                float pEffFloor,
                float minIceCutoff,
                float seaLevelY,
                float gamma,
                float nGlen,
                float aDot,
                float mDot,
                float cS,
                float mExp,
                float rho,
                float g,
                float kG,
                float lExp,
                float lambda,
                float kT,
                boolean pwlEnabled,
                boolean useErosionMatrixMode,
                int pwlNumSegments,
                float pwlUMax,
                boolean pwlClampAboveUMax,
                boolean pwlZeroOnNonPositiveU
        ) {
            this(
                    new CustomSettings(
                            picardIters, sorIters, dt, omegaSor, dMax, sMax, pEffFloor, 0.0f,
                            minIceCutoff, seaLevelY, aDot, mDot, cS, kG, kT,
                            pwlEnabled, useErosionMatrixMode, pwlNumSegments, pwlUMax,
                            pwlClampAboveUMax, pwlZeroOnNonPositiveU,
                            false, false, 0.0f,
                            false, false, true, 1200.0f, 150.0f, 1.0f, 0.0f,
                            false, true, true, 0.15f, 0.02f, 5.0f, -512.0f,
                            SolverKind.SOR, 100, 1e-5f, 0.0f, 1024.0f, 10.0f
                    ),
                    new FixedSettings(
                            rho, g, nGlen, gamma, mExp, lExp, lambda, 1e-6f, 1e-7f, 1e-4f
                    )
            );
        }

        public PhysicConfig(
                int picardIters,
                int sorIters,
                float dt,
                float omegaSor,
                float dMax,
                float sMax,
                float pEffFloor,
                float minIceCutoff,
                float seaLevelY,
                float gamma,
                float nGlen,
                float aDot,
                float mDot,
                float cS,
                float mExp,
                float rho,
                float g,
                float kG,
                float lExp,
                float lambda,
                float kT
        ) {
            this(
                    picardIters, sorIters, dt, omegaSor, dMax, sMax, pEffFloor,
                    minIceCutoff, seaLevelY, gamma, nGlen, aDot, mDot, cS, mExp,
                    rho, g, kG, lExp, lambda, kT,
                    true, false, DEFAULT_PWL_SEGMENTS, DEFAULT_PWL_U_MAX, true, true
            );
        }

        public int picardIters()             { return custom.picardIters(); }
        public int sorIters()                { return custom.sorIters(); }
        public float dt()                    { return custom.dt(); }
        public float omegaSor()              { return custom.omegaSor(); }
        public float dMax()                  { return custom.dMax(); }
        public float sMax()                  { return custom.sMax(); }
        public float pEffFloor()             { return custom.pEffFloor(); }
        public float minIceCutoff()          { return custom.minIceCutoff(); }
        public float seaLevelY()             { return custom.seaLevelY(); }
        public float gamma()                 { return fixed.gamma(); }
        public float nGlen()                 { return fixed.nGlen(); }
        public float aDot()                  { return custom.aDot(); }
        public float mDot()                  { return custom.mDot(); }
        public float cS()                    { return custom.cS(); }
        public float mExp()                  { return fixed.mExp(); }
        public float rho()                   { return fixed.rho(); }
        public float g()                     { return fixed.g(); }
        public float kG()                    { return custom.kG(); }
        public float lExp()                  { return fixed.lExp(); }
        public float lambda()                { return fixed.lambda(); }
        public float kT()                    { return custom.kT(); }
        public boolean pwlEnabled()          { return custom.pwlEnabled(); }
        public boolean useErosionMatrixMode(){ return custom.useErosionMatrixMode(); }
        public int pwlNumSegments()          { return custom.pwlNumSegments(); }
        public float pwlUMax()               { return custom.pwlUMax(); }
        public boolean pwlClampAboveUMax()   { return custom.pwlClampAboveUMax(); }
        public boolean pwlZeroOnNonPositiveU(){ return custom.pwlZeroOnNonPositiveU(); }
    }

    // =========================================================================
    // MEMORY LAYOUT DEFINITIONS (PANAMA FFM - KHỚP 100% C STRUCTS)
    // =========================================================================
    public static final StructLayout GLACIAL_SIA_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_INT.withName("width"),
            ValueLayout.JAVA_INT.withName("height"),
            ValueLayout.JAVA_INT.withName("picard_iters"),
            ValueLayout.JAVA_FLOAT.withName("dt"),
            ValueLayout.JAVA_FLOAT.withName("gamma"),
            ValueLayout.JAVA_FLOAT.withName("n_glen"),
            ValueLayout.JAVA_FLOAT.withName("a_dot"),
            ValueLayout.JAVA_FLOAT.withName("m_dot"),
            ValueLayout.JAVA_FLOAT.withName("c_s"),
            ValueLayout.JAVA_FLOAT.withName("m_exp"),
            ValueLayout.JAVA_FLOAT.withName("rho"),
            ValueLayout.JAVA_FLOAT.withName("g"),
            ValueLayout.JAVA_FLOAT.withName("k_g"),
            ValueLayout.JAVA_FLOAT.withName("l_exp"),
            ValueLayout.JAVA_FLOAT.withName("lambda"),
            ValueLayout.JAVA_FLOAT.withName("k_t"),
            ValueLayout.ADDRESS.withName("z"),
            ValueLayout.ADDRESS.withName("h_curr"),
            ValueLayout.ADDRESS.withName("h_next"),
            ValueLayout.ADDRESS.withName("slope_s"),
            ValueLayout.ADDRESS.withName("mask_m"),
            ValueLayout.ADDRESS.withName("d_curr"),
            ValueLayout.ADDRESS.withName("d_next"),
            ValueLayout.ADDRESS.withName("u_sliding"),
            ValueLayout.ADDRESS.withName("erosion_e"),
            ValueLayout.ADDRESS.withName("flux_q"),
            ValueLayout.ADDRESS.withName("area_a"),
            ValueLayout.ADDRESS.withName("lap_rhs_z")
    );

    public static final StructLayout FLOAT_MATRIX_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.ADDRESS.withName("data"),
            ValueLayout.JAVA_INT.withName("width"),
            ValueLayout.JAVA_INT.withName("height")
    );

    public static final StructLayout HV_EROSION_PWL_OPTIONS_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_FLOAT.withName("u_min"),
            ValueLayout.JAVA_BOOLEAN.withName("enabled"),
            ValueLayout.JAVA_BOOLEAN.withName("use_matrix_mode"),
            ValueLayout.JAVA_BOOLEAN.withName("clamp_above_u_max"),
            ValueLayout.JAVA_BOOLEAN.withName("zero_on_non_positive_u")
    );

    public static final StructLayout HV_EROSION_PWL_TABLE_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_INT.withName("num_segments"),
            ValueLayout.JAVA_FLOAT.withName("u_min"),
            ValueLayout.JAVA_FLOAT.withName("u_max"),
            ValueLayout.JAVA_FLOAT.withName("inv_step"),
            ValueLayout.ADDRESS.withName("m_lut"),
            ValueLayout.ADDRESS.withName("b_lut"),
            FLOAT_MATRIX_LAYOUT.withName("mat_m_diag"),
            FLOAT_MATRIX_LAYOUT.withName("mat_b_vec"),
            HV_EROSION_PWL_OPTIONS_LAYOUT.withName("opts"),
            ValueLayout.JAVA_BOOLEAN.withName("c_allocated_buffers"),
            MemoryLayout.paddingLayout(7)
    );

    public static final StructLayout HV_EXNER_SOR_OPTIONS_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_BOOLEAN.withName("enabled"),
            ValueLayout.JAVA_BOOLEAN.withName("use_matrix_mode"),
            MemoryLayout.paddingLayout(2),
            ValueLayout.JAVA_INT.withName("sor_iters"),
            ValueLayout.JAVA_FLOAT.withName("omega_sor"),
            ValueLayout.JAVA_FLOAT.withName("flow_yaw_rad"),
            ValueLayout.JAVA_FLOAT.withName("grad_eps"),
            ValueLayout.JAVA_FLOAT.withName("deg_eps")
    );

    public static final StructLayout HV_EXNER_SOR_SYSTEM_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_INT.withName("width"),
            ValueLayout.JAVA_INT.withName("height"),
            ValueLayout.JAVA_FLOAT.withName("dx"),
            ValueLayout.JAVA_FLOAT.withName("dt"),
            ValueLayout.JAVA_FLOAT.withName("lambda"),
            ValueLayout.JAVA_FLOAT.withName("k_t"),
            FLOAT_MATRIX_LAYOUT.withName("mat_c_east"),
            FLOAT_MATRIX_LAYOUT.withName("mat_c_west"),
            FLOAT_MATRIX_LAYOUT.withName("mat_c_north"),
            FLOAT_MATRIX_LAYOUT.withName("mat_c_south"),
            FLOAT_MATRIX_LAYOUT.withName("mat_rhs"),
            HV_EXNER_SOR_OPTIONS_LAYOUT.withName("opts"),
            ValueLayout.JAVA_BOOLEAN.withName("c_allocated_buffers"),
            MemoryLayout.paddingLayout(7)
    );

    public static final StructLayout HV_ELA_MASK_OPTIONS_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_BOOLEAN.withName("enabled"),
            ValueLayout.JAVA_BOOLEAN.withName("use_matrix_mode"),
            ValueLayout.JAVA_BOOLEAN.withName("clamp_output_01"),
            MemoryLayout.paddingLayout(1),
            ValueLayout.JAVA_FLOAT.withName("z_ela"),
            ValueLayout.JAVA_FLOAT.withName("delta"),
            ValueLayout.JAVA_FLOAT.withName("min_delta"),
            ValueLayout.JAVA_FLOAT.withName("mask_scale"),
            ValueLayout.JAVA_FLOAT.withName("phase_yaw_rad")
    );

    public static final StructLayout HV_ELA_MASK_SYSTEM_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_INT.withName("width"),
            ValueLayout.JAVA_INT.withName("height"),
            FLOAT_MATRIX_LAYOUT.withName("mat_mask"),
            HV_ELA_MASK_OPTIONS_LAYOUT.withName("opts"),
            ValueLayout.JAVA_BOOLEAN.withName("c_allocated_buffers"),
            MemoryLayout.paddingLayout(7)
    );

    public static final StructLayout HV_LATERAL_OD_OPTIONS_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_BOOLEAN.withName("enabled"),
            ValueLayout.JAVA_BOOLEAN.withName("apply_ice_mask"),
            ValueLayout.JAVA_BOOLEAN.withName("scale_by_dt"),
            MemoryLayout.paddingLayout(1),
            ValueLayout.JAVA_FLOAT.withName("k_lat"),
            ValueLayout.JAVA_FLOAT.withName("k_od"),
            ValueLayout.JAVA_FLOAT.withName("max_dz_per_step"),
            ValueLayout.JAVA_FLOAT.withName("min_bed_z")
    );

    public static final StructLayout HV_LATERAL_OD_SYSTEM_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_INT.withName("width"),
            ValueLayout.JAVA_INT.withName("height"),
            ValueLayout.JAVA_FLOAT.withName("dx"),
            ValueLayout.JAVA_FLOAT.withName("dt"),
            ValueLayout.ADDRESS.withName("e_lat_out"),
            ValueLayout.ADDRESS.withName("e_od_out"),
            ValueLayout.ADDRESS.withName("laplacian_z_out"),
            HV_LATERAL_OD_OPTIONS_LAYOUT.withName("opts"),
            ValueLayout.JAVA_BOOLEAN.withName("c_allocated_buffers"),
            MemoryLayout.paddingLayout(3)
    );

    public static final StructLayout HV_POOL_CTX = MemoryLayout.structLayout(
            ValueLayout.ADDRESS.withName("eq"),
            ValueLayout.ADDRESS.withName("erosion_pwl"),
            ValueLayout.ADDRESS.withName("exner_sor"),
            ValueLayout.ADDRESS.withName("ela_mask"),
            ValueLayout.ADDRESS.withName("lateral_od"),
            ValueLayout.JAVA_FLOAT.withName("dx"),
            ValueLayout.JAVA_FLOAT.withName("omega_sor"),
            ValueLayout.JAVA_INT.withName("sor_iters"),
            ValueLayout.JAVA_FLOAT.withName("d_blend"),
            ValueLayout.JAVA_FLOAT.withName("d_max"),
            ValueLayout.JAVA_FLOAT.withName("s_max"),
            ValueLayout.JAVA_FLOAT.withName("p_eff_floor"),
            MemoryLayout.paddingLayout(4)
    );

    public static final StructLayout HV_ICE_SOLVER_FLAGS_LAYOUT = MemoryLayout.structLayout(
            ValueLayout.JAVA_BOOLEAN.withName("use_sor"),
            ValueLayout.JAVA_BOOLEAN.withName("use_cg"),
            ValueLayout.JAVA_BOOLEAN.withName("use_bicgstab"),
            MemoryLayout.paddingLayout(1)
    );

    public static final StructLayout HV_ICE_FLOW_PARAMS = MemoryLayout.structLayout(
            ValueLayout.JAVA_INT.withName("width"),
            ValueLayout.JAVA_INT.withName("height"),
            ValueLayout.JAVA_INT.withName("picard_iters"),
            ValueLayout.JAVA_INT.withName("linear_iters"),
            ValueLayout.JAVA_FLOAT.withName("dx"),
            ValueLayout.JAVA_FLOAT.withName("dy"),
            ValueLayout.JAVA_FLOAT.withName("dt"),
            ValueLayout.JAVA_FLOAT.withName("gamma"),
            ValueLayout.JAVA_FLOAT.withName("omega_sor"),
            ValueLayout.JAVA_FLOAT.withName("tol"),
            ValueLayout.JAVA_FLOAT.withName("a_dot_default"),
            ValueLayout.JAVA_FLOAT.withName("m_dot_default"),
            ValueLayout.JAVA_FLOAT.withName("min_h"),
            ValueLayout.JAVA_FLOAT.withName("max_h"),
            ValueLayout.JAVA_FLOAT.withName("grad_s_cap"),
            HV_ICE_SOLVER_FLAGS_LAYOUT.withName("solver_flags"),
            ValueLayout.JAVA_INT.withName("active_solver")
    );

    public static final StructLayout ICE_FLOW_GRID = MemoryLayout.structLayout(
            FLOAT_MATRIX_LAYOUT.withName("h"),
            FLOAT_MATRIX_LAYOUT.withName("z"),
            FLOAT_MATRIX_LAYOUT.withName("s"),
            FLOAT_MATRIX_LAYOUT.withName("accum"),
            FLOAT_MATRIX_LAYOUT.withName("melt"),
            FLOAT_MATRIX_LAYOUT.withName("grad_x"),
            FLOAT_MATRIX_LAYOUT.withName("grad_y")
    );

    public static final StructLayout STENCIL5 = MemoryLayout.structLayout(
            ValueLayout.JAVA_INT.withName("count"),
            MemoryLayout.paddingLayout(4),
            ValueLayout.JAVA_DOUBLE.withName("c"),
            ValueLayout.JAVA_DOUBLE.withName("w"),
            ValueLayout.JAVA_DOUBLE.withName("e"),
            ValueLayout.JAVA_DOUBLE.withName("s"),
            ValueLayout.JAVA_DOUBLE.withName("n")
    );

    public static final StructLayout HV_ICE_FLOW_CTX_LAYOUT = MemoryLayout.structLayout(
            HV_ICE_FLOW_PARAMS.withName("p"),
            MemoryLayout.paddingLayout(4),
            ValueLayout.ADDRESS.withName("pool"),
            ValueLayout.ADDRESS.withName("ffi_ctx"),
            ValueLayout.JAVA_INT.withName("job_counter"),
            ValueLayout.JAVA_INT.withName("last_status"),
            ICE_FLOW_GRID.withName("grid"),
            ValueLayout.ADDRESS.withName("h_curr_d"),
            ValueLayout.ADDRESS.withName("h_work_d"),
            ValueLayout.ADDRESS.withName("z_d"),
            ValueLayout.ADDRESS.withName("d_k"),
            ValueLayout.ADDRESS.withName("rhs"),
            STENCIL5.withName("A_mat"),
            ValueLayout.ADDRESS.withName("r"),
            ValueLayout.ADDRESS.withName("r0"),
            ValueLayout.ADDRESS.withName("u"),
            ValueLayout.ADDRESS.withName("v"),
            ValueLayout.ADDRESS.withName("q"),
            ValueLayout.ADDRESS.withName("t")
    );

    // =========================================================================
    // VARHANDLES CHO CÁC SETTINGS & CON TRỎ STRUCT (KHÔNG TRA CỨU ĐỘNG)
    // =========================================================================
    private static final VarHandle VH_EQ_WIDTH        = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("width"));
    private static final VarHandle VH_EQ_HEIGHT       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("height"));
    private static final VarHandle VH_EQ_PICARD_ITERS = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("picard_iters"));
    private static final VarHandle VH_EQ_DT           = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("dt"));
    private static final VarHandle VH_EQ_GAMMA        = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("gamma"));
    private static final VarHandle VH_EQ_N_GLEN       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("n_glen"));
    private static final VarHandle VH_EQ_A_DOT        = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("a_dot"));
    private static final VarHandle VH_EQ_M_DOT        = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("m_dot"));
    private static final VarHandle VH_EQ_CS           = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("c_s"));
    private static final VarHandle VH_EQ_M_EXP        = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("m_exp"));
    private static final VarHandle VH_EQ_RHO          = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("rho"));
    private static final VarHandle VH_EQ_G            = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("g"));
    private static final VarHandle VH_EQ_KG           = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("k_g"));
    private static final VarHandle VH_EQ_L_EXP        = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("l_exp"));
    private static final VarHandle VH_EQ_LAMBDA       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("lambda"));
    private static final VarHandle VH_EQ_KT           = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("k_t"));

    private static final VarHandle VH_EQ_Z            = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("z"));
    private static final VarHandle VH_EQ_H_CURR       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("h_curr"));
    private static final VarHandle VH_EQ_H_NEXT       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("h_next"));
    private static final VarHandle VH_EQ_SLOPE_S      = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("slope_s"));
    private static final VarHandle VH_EQ_MASK_M       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("mask_m"));
    private static final VarHandle VH_EQ_D_CURR       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("d_curr"));
    private static final VarHandle VH_EQ_D_NEXT       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("d_next"));
    private static final VarHandle VH_EQ_U_SLIDING    = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("u_sliding"));
    private static final VarHandle VH_EQ_EROSION_E    = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("erosion_e"));
    private static final VarHandle VH_EQ_FLUX_Q       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("flux_q"));
    private static final VarHandle VH_EQ_AREA_A       = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("area_a"));
    private static final VarHandle VH_EQ_LAP_RHS_Z    = GLACIAL_SIA_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("lap_rhs_z"));

    private static final VarHandle VH_ARGS_EQ         = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("eq"));
    private static final VarHandle VH_ARGS_PWL        = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("erosion_pwl"));
    private static final VarHandle VH_ARGS_EXNER_SOR  = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("exner_sor"));
    private static final VarHandle VH_ARGS_ELA        = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("ela_mask"));
    private static final VarHandle VH_ARGS_LATERAL_OD = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("lateral_od"));
    private static final VarHandle VH_ARGS_DX         = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("dx"));
    private static final VarHandle VH_ARGS_OMEGA_SOR  = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("omega_sor"));
    private static final VarHandle VH_ARGS_SOR_ITERS  = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("sor_iters"));
    private static final VarHandle VH_ARGS_D_BLEND    = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("d_blend"));
    private static final VarHandle VH_ARGS_D_MAX      = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("d_max"));
    private static final VarHandle VH_ARGS_S_MAX      = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("s_max"));
    private static final VarHandle VH_ARGS_PEFF_FLOOR = HV_POOL_CTX.varHandle(MemoryLayout.PathElement.groupElement("p_eff_floor"));

    private static final VarHandle VH_PWL_OPT_U_MIN                  = HV_EROSION_PWL_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("u_min"));
    private static final VarHandle VH_PWL_OPT_ENABLED                = HV_EROSION_PWL_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("enabled"));
    private static final VarHandle VH_PWL_OPT_USE_MATRIX_MODE        = HV_EROSION_PWL_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("use_matrix_mode"));
    private static final VarHandle VH_PWL_OPT_CLAMP_ABOVE_U_MAX      = HV_EROSION_PWL_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("clamp_above_u_max"));
    private static final VarHandle VH_PWL_OPT_ZERO_ON_NON_POSITIVE_U = HV_EROSION_PWL_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("zero_on_non_positive_u"));

    private static final VarHandle VH_EXNER_OPT_ENABLED         = HV_EXNER_SOR_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("enabled"));
    private static final VarHandle VH_EXNER_OPT_USE_MATRIX_MODE = HV_EXNER_SOR_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("use_matrix_mode"));
    private static final VarHandle VH_EXNER_OPT_SOR_ITERS      = HV_EXNER_SOR_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("sor_iters"));
    private static final VarHandle VH_EXNER_OPT_OMEGA_SOR      = HV_EXNER_SOR_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("omega_sor"));
    private static final VarHandle VH_EXNER_OPT_FLOW_YAW_RAD   = HV_EXNER_SOR_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("flow_yaw_rad"));
    private static final VarHandle VH_EXNER_OPT_GRAD_EPS       = HV_EXNER_SOR_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("grad_eps"));
    private static final VarHandle VH_EXNER_OPT_DEG_EPS        = HV_EXNER_SOR_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("deg_eps"));

    private static final VarHandle VH_ELA_OPT_ENABLED         = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("enabled"));
    private static final VarHandle VH_ELA_OPT_USE_MATRIX_MODE = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("use_matrix_mode"));
    private static final VarHandle VH_ELA_OPT_CLAMP_OUTPUT_01 = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("clamp_output_01"));
    private static final VarHandle VH_ELA_OPT_Z_ELA           = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("z_ela"));
    private static final VarHandle VH_ELA_OPT_DELTA           = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("delta"));
    private static final VarHandle VH_ELA_OPT_MIN_DELTA       = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("min_delta"));
    private static final VarHandle VH_ELA_OPT_MASK_SCALE      = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("mask_scale"));
    private static final VarHandle VH_ELA_OPT_PHASE_YAW_RAD   = HV_ELA_MASK_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("phase_yaw_rad"));

    private static final VarHandle VH_LAT_OPT_ENABLED         = HV_LATERAL_OD_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("enabled"));
    private static final VarHandle VH_LAT_OPT_APPLY_ICE_MASK  = HV_LATERAL_OD_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("apply_ice_mask"));
    private static final VarHandle VH_LAT_OPT_SCALE_BY_DT     = HV_LATERAL_OD_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("scale_by_dt"));
    private static final VarHandle VH_LAT_OPT_K_LAT           = HV_LATERAL_OD_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("k_lat"));
    private static final VarHandle VH_LAT_OPT_K_OD            = HV_LATERAL_OD_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("k_od"));
    private static final VarHandle VH_LAT_OPT_MAX_DZ_PER_STEP = HV_LATERAL_OD_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("max_dz_per_step"));
    private static final VarHandle VH_LAT_OPT_MIN_BED_Z       = HV_LATERAL_OD_OPTIONS_LAYOUT.varHandle(MemoryLayout.PathElement.groupElement("min_bed_z"));

    // =========================================================================
    // FIELD INSTANCES & METHOD HANDLES (DOWN CALLS)
    // =========================================================================
    private final SymbolLookup lookup;
    private final Linker linker;
    private final MemorySegment poolPtr;
    private final CustomSettings customSettings;
    private final FixedSettings fixedSettings;
    private final TileLoader tileLoader;
    private final TileWriter tileWriter;
    private final ExecutorService virtualIoExecutor;
    private final Semaphore arenaPermits;

    // Core PDE & FFI MethodHandles
    public final MethodHandle mhCreateCtx;
    public final MethodHandle mhDestroyCtx;
    public final MethodHandle mhExec;
    public final MethodHandle mhSubmitDag;
    public final MethodHandle runGlacialStep;

    // PWL MethodHandles
    public final MethodHandle mhBuildPwl;
    public final MethodHandle mhDestroyPwl;

    // Exner SOR MethodHandles
    public final MethodHandle mhInitExnerSor;
    public final MethodHandle mhSolveExnerSor;
    public final MethodHandle mhDestroyExnerSor;

    // ELA Mask MethodHandles
    public final MethodHandle mhInitElaMask;
    public final MethodHandle mhComputeElaMask;
    public final MethodHandle mhDestroyElaMask;

    // Lateral Overdeepening MethodHandles
    public final MethodHandle mhInitLateralOd;
    public final MethodHandle mhSolveLateralOd;
    public final MethodHandle mhDestroyLateralOd;

    // IceFlow Krylov Solver MethodHandles
    public final MethodHandle mhIceFlowCreate;
    public final MethodHandle mhIceFlowSetSolverFlags;
    public final MethodHandle mhIceFlowLoadGrid;
    public final MethodHandle mhIceFlowRunSync;
    public final MethodHandle mhIceFlowSubmitAsync;
    public final MethodHandle mhIceFlowPollDone;
    public final MethodHandle mhIceFlowWaitDone;
    public final MethodHandle mhIceFlowReadOutputs;
    public final MethodHandle mhIceFlowExtractSubgrid;
    public final MethodHandle mhIceFlowDestroy;

    // Constructor nhận CustomSettings và FixedSettings tường minh
    public GlacialHV(
            SymbolLookup lookup,
            Linker linker,
            MemorySegment poolPtr,
            CustomSettings customSettings,
            FixedSettings fixedSettings,
            TileLoader tileLoader,
            TileWriter tileWriter,
            int maxConcurrentNativeArenas
    ) {
        this.lookup = Objects.requireNonNull(lookup, "lookup");
        this.linker = Objects.requireNonNull(linker, "linker");
        this.poolPtr = Objects.requireNonNull(poolPtr, "poolPtr");
        this.customSettings = Objects.requireNonNull(customSettings, "customSettings");
        this.fixedSettings = Objects.requireNonNull(fixedSettings, "fixedSettings");
        this.tileLoader = Objects.requireNonNull(tileLoader, "tileLoader");
        this.tileWriter = Objects.requireNonNull(tileWriter, "tileWriter");
        this.arenaPermits = new Semaphore(Math.max(1, maxConcurrentNativeArenas));
        this.virtualIoExecutor = Executors.newVirtualThreadPerTaskExecutor();

        this.mhCreateCtx = linker.downcallHandle(
                find(lookup, "hv_ffi_create_context"),
                FunctionDescriptor.of(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_LONG,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhDestroyCtx = linker.downcallHandle(
                find(lookup, "hv_ffi_destroy_context"),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );

        this.mhExec = linker.downcallHandle(
                find(lookup, "hv_ffi_exec"),
                FunctionDescriptor.of(
                        ValueLayout.JAVA_INT,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT
                )
        );

        this.mhSubmitDag = linker.downcallHandle(
                find(lookup, "hv_ffi_submit_dag"),
                FunctionDescriptor.of(
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.runGlacialStep = linker.downcallHandle(
                find(lookup, "hv_run_glacial_step"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhBuildPwl = linker.downcallHandle(
                find(lookup, "hv_ffi_build_erosion_pwl"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN
                )
        );

        this.mhDestroyPwl = linker.downcallHandle(
                find(lookup, "hv_pwl_destroy"),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );

        this.mhInitExnerSor = linker.downcallHandle(
                find(lookup, "hv_ffi_init_exner_sor"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhSolveExnerSor = linker.downcallHandle(
                find(lookup, "hv_exner_sor_solve"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhDestroyExnerSor = linker.downcallHandle(
                find(lookup, "hv_exner_sor_destroy"),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );

        this.mhInitElaMask = linker.downcallHandle(
                find(lookup, "hv_ffi_init_ela_mask"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhComputeElaMask = linker.downcallHandle(
                find(lookup, "hv_ela_mask_compute"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhDestroyElaMask = linker.downcallHandle(
                find(lookup, "hv_ela_mask_destroy"),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );

        this.mhInitLateralOd = linker.downcallHandle(
                find(lookup, "hv_ffi_init_lateral_od"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT
                )
        );

        this.mhSolveLateralOd = linker.downcallHandle(
                find(lookup, "hv_lateral_od_solve"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhDestroyLateralOd = linker.downcallHandle(
                find(lookup, "hv_lateral_od_destroy"),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );

        this.mhIceFlowCreate = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_create"),
                FunctionDescriptor.of(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_FLOAT,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_LONG
                )
        );

        this.mhIceFlowSetSolverFlags = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_set_solver_flags"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.JAVA_BOOLEAN
                )
        );

        this.mhIceFlowLoadGrid = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_load_grid"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhIceFlowRunSync = linker.downcallHandle(
                find(lookup, "hv_ice_flow_run_sync"),
                FunctionDescriptor.of(
                        ValueLayout.JAVA_INT,
                        ValueLayout.ADDRESS
                )
        );

        this.mhIceFlowSubmitAsync = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_submit_async"),
                FunctionDescriptor.of(
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.ADDRESS
                )
        );

        this.mhIceFlowPollDone = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_poll_done"),
                FunctionDescriptor.of(
                        ValueLayout.JAVA_BOOLEAN,
                        ValueLayout.ADDRESS
                )
        );

        this.mhIceFlowWaitDone = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_wait_done"),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );

        this.mhIceFlowReadOutputs = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_read_outputs"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS,
                        ValueLayout.ADDRESS
                )
        );

        this.mhIceFlowExtractSubgrid = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_extract_subgrid"),
                FunctionDescriptor.ofVoid(
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT,
                        ValueLayout.ADDRESS,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT,
                        ValueLayout.JAVA_INT
                )
        );

        this.mhIceFlowDestroy = linker.downcallHandle(
                find(lookup, "hv_ffi_iceflow_destroy"),
                FunctionDescriptor.ofVoid(ValueLayout.ADDRESS)
        );
    }

    // Constructor gốc nhận PhysicConfig (duy trì tương thích 100%)
    public GlacialHV(
            SymbolLookup lookup,
            Linker linker,
            MemorySegment poolPtr,
            PhysicConfig physics,
            TileLoader tileLoader,
            TileWriter tileWriter,
            int maxConcurrentNativeArenas
    ) {
        this(
                lookup,
                linker,
                poolPtr,
                physics.custom(),
                physics.fixed(),
                tileLoader,
                tileWriter,
                maxConcurrentNativeArenas
        );
    }

    public static SymbolLookup openLibrary(String libName, Arena arena) {
        return SymbolLookup.libraryLookup(System.mapLibraryName(libName), arena);
    }

    private static MemorySegment find(SymbolLookup lookup, String name) {
        return lookup.find(name).orElseThrow(() -> new UnsatisfiedLinkError("Missing symbol: " + name));
    }

    public record TileSpec(
            int tileX,
            int tileZ,
            int originWorldX,
            int originWorldZ,
            int width,
            int height,
            float dx
    ) {
        public int cellCount() {
            return width * height;
        }
    }

    public record TileInputData(
            TileSpec spec,
            Cell[] targetCells,
            float[] baseElevationZ,
            float[] initIceThicknessH
    ) {
        public TileInputData {
            Objects.requireNonNull(spec, "spec");
            Objects.requireNonNull(targetCells, "targetCells");
            if (targetCells.length != spec.cellCount()) {
                throw new IllegalArgumentException(
                        "targetCells length (" + targetCells.length + ") != cellCount (" + spec.cellCount() + ")"
                );
            }
        }
    }

    public record TileOutput(
            TileSpec spec,
            Cell[] cells,
            float[] iceThickness,
            int[] iceTopY,
            float[] waterSurfaceY
    ) {}

    @FunctionalInterface
    public interface TileLoader {
        TileInputData load(TileSpec spec) throws Exception;
    }

    @FunctionalInterface
    public interface TileWriter {
        void onReadyForGen(TileOutput output) throws Exception;
    }

    public static final class GlacialWriteBack {
        public record GlacialTile(
                Cell[] cells,
                float[] iceThickness,
                int[] iceTopY,
                float[] waterSurfaceY
        ) {}

        private GlacialWriteBack() {}

        public static GlacialTile writeBack(
                Cell[] targetCells,
                int width,
                int height,
                float[] finalBedZ,
                float[] finalIceH,
                float[] slopeS,
                float[] erosionE,
                float[] fluxQ,
                float seaLevelY,
                float minIceCutoff
        ) {
            int n = Math.min(targetCells.length, width * height);
            float[] iceHOut = new float[n];
            int[] iceTopOut = new int[n];
            float[] waterYOut = new float[n];

            for (int i = 0; i < n; i++) {
                Cell c = targetCells[i];
                if (c == null) {
                    continue;
                }

                float z = finalBedZ[i];
                float h = Math.max(0.0f, finalIceH[i]);
                float effectiveH = (h >= minIceCutoff) ? h : 0.0f;
                float waterY = (z < seaLevelY) ? seaLevelY : z;

                c.height = z;
                c.waterLevel = waterY;
                if (slopeS != null && i < slopeS.length) {
                    c.gradient = slopeS[i];
                }
                if (erosionE != null && i < erosionE.length) {
                    c.erosion = erosionE[i];
                    c.localErosion2 = erosionE[i];
                }
                if (fluxQ != null && i < fluxQ.length) {
                    c.sediment2 = fluxQ[i];
                }

                waterYOut[i] = waterY;
                iceHOut[i] = effectiveH;
                iceTopOut[i] = (effectiveH > 0.0f)
                        ? Math.max(Math.round(z), Math.round(z + effectiveH))
                        : Math.round(z);
            }

            return new GlacialTile(targetCells, iceHOut, iceTopOut, waterYOut);
        }
    }

    private record NativeSession(
            Arena arena,
            MemorySegment eqSeg,
            MemorySegment argsSeg,
            MemorySegment ffiCtxPtr
    ) implements AutoCloseable {
        MemorySegment allocateAlignedFloats(long count) {
            long bytes = Math.max(CACHE_LINE, count * Float.BYTES);
            return arena.allocate(bytes, CACHE_LINE);
        }

        @Override
        public void close() {
            if (arena.scope().isAlive()) {
                arena.close();
            }
        }
    }

    private NativeSession openSession(
            int width,
            int height,
            int picardIters,
            float dt,
            MemorySegment javaInBuf,
            MemorySegment javaOutBuf,
            long dataSize
    ) {
        Arena arena = Arena.ofConfined();
        MemorySegment eqSeg = arena.allocate(GLACIAL_SIA_LAYOUT);
        MemorySegment argsSeg = arena.allocate(HV_POOL_CTX);

        // VarHandle ghi thiết lập hình học & bước thời gian vào eqSeg
        VH_EQ_WIDTH.set(eqSeg, 0L, width);
        VH_EQ_HEIGHT.set(eqSeg, 0L, height);
        VH_EQ_PICARD_ITERS.set(eqSeg, 0L, picardIters);
        VH_EQ_DT.set(eqSeg, 0L, dt);

        // VarHandle liên kết eq vào args
        VH_ARGS_EQ.set(argsSeg, 0L, eqSeg);
        VH_ARGS_PWL.set(argsSeg, 0L, MemorySegment.NULL);
        VH_ARGS_EXNER_SOR.set(argsSeg, 0L, MemorySegment.NULL);
        VH_ARGS_ELA.set(argsSeg, 0L, MemorySegment.NULL);
        VH_ARGS_LATERAL_OD.set(argsSeg, 0L, MemorySegment.NULL);

        try {
            MemorySegment inAddr = (javaInBuf != null) ? javaInBuf : MemorySegment.NULL;
            MemorySegment outAddr = (javaOutBuf != null) ? javaOutBuf : MemorySegment.NULL;
            MemorySegment ctxPtr = (MemorySegment) mhCreateCtx.invokeExact(
                    poolPtr, inAddr, outAddr, dataSize, eqSeg, argsSeg
            );
            if (ctxPtr.equals(MemorySegment.NULL)) {
                throw new IllegalStateException("hv_ffi_create_context returned NULL");
            }
            return new NativeSession(arena, eqSeg, argsSeg, ctxPtr);
        } catch (Throwable t) {
            if (arena.scope().isAlive()) {
                arena.close();
            }
            throw new RuntimeException("Failed to initialize native glacial context", t);
        }
    }

    private void closeSession(NativeSession session) {
        if (session == null) {
            return;
        }
        try {
            if (!session.ffiCtxPtr().equals(MemorySegment.NULL)) {
                mhDestroyCtx.invokeExact(session.ffiCtxPtr());
            }
        } catch (Throwable ignored) {
        } finally {
            session.close();
        }
    }

    private void applySettingsAndSolver(NativeSession session, float dx, int width, int height) {
        MemorySegment eqSeg = session.eqSeg();
        MemorySegment argsSeg = session.argsSeg();

        // 1. Ghi Fixed Settings (Hằng số vật lý) vào eqSeg qua VarHandle
        VH_EQ_GAMMA.set(eqSeg, 0L, fixedSettings.gamma());
        VH_EQ_N_GLEN.set(eqSeg, 0L, fixedSettings.nGlen());
        VH_EQ_M_EXP.set(eqSeg, 0L, fixedSettings.mExp());
        VH_EQ_RHO.set(eqSeg, 0L, fixedSettings.rho());
        VH_EQ_G.set(eqSeg, 0L, fixedSettings.g());
        VH_EQ_L_EXP.set(eqSeg, 0L, fixedSettings.lExp());
        VH_EQ_LAMBDA.set(eqSeg, 0L, fixedSettings.lambda());

        // 2. Ghi Custom Settings (Tham số tùy chỉnh) vào eqSeg qua VarHandle
        VH_EQ_A_DOT.set(eqSeg, 0L, customSettings.aDot());
        VH_EQ_M_DOT.set(eqSeg, 0L, customSettings.mDot());
        VH_EQ_CS.set(eqSeg, 0L, customSettings.cS());
        VH_EQ_KG.set(eqSeg, 0L, customSettings.kG());
        VH_EQ_KT.set(eqSeg, 0L, customSettings.kT());

        // 3. Ghi Solver & Pool Args vào argsSeg qua VarHandle
        VH_ARGS_DX.set(argsSeg, 0L, dx);
        VH_ARGS_SOR_ITERS.set(argsSeg, 0L, customSettings.sorIters());
        VH_ARGS_OMEGA_SOR.set(argsSeg, 0L, customSettings.omegaSor());
        VH_ARGS_D_BLEND.set(argsSeg, 0L, customSettings.dBlend());
        VH_ARGS_D_MAX.set(argsSeg, 0L, customSettings.dMax());
        VH_ARGS_S_MAX.set(argsSeg, 0L, customSettings.sMax());
        VH_ARGS_PEFF_FLOOR.set(argsSeg, 0L, customSettings.pEffFloor());

        // 4. Khởi tạo PWL Erosion Table nếu bật (bộ đệm nội bộ do C quản lý nếu truyền NULL)
        MemorySegment pwlTblPtr = setupErosionPwl(session, width, height);
        VH_ARGS_PWL.set(argsSeg, 0L, pwlTblPtr);

        // 5. Khởi tạo Exner SOR System nếu bật
        MemorySegment exnerSysPtr = setupExnerSor(session, width, height, dx);
        VH_ARGS_EXNER_SOR.set(argsSeg, 0L, exnerSysPtr);

        // 6. Khởi tạo ELA Mask System nếu bật
        MemorySegment elaSysPtr = setupElaMask(session, width, height);
        VH_ARGS_ELA.set(argsSeg, 0L, elaSysPtr);

        // 7. Khởi tạo Lateral Overdeepening System nếu bật
        MemorySegment latSysPtr = setupLateralOd(session, width, height, dx);
        VH_ARGS_LATERAL_OD.set(argsSeg, 0L, latSysPtr);
    }

    private MemorySegment setupErosionPwl(NativeSession session, int width, int height) {
        if (!customSettings.pwlEnabled()) {
            return MemorySegment.NULL;
        }

        int segs = Math.max(1, customSettings.pwlNumSegments());
        Arena arena = session.arena();
        MemorySegment tblSeg = arena.allocate(HV_EROSION_PWL_TABLE_LAYOUT);

        // Các buffer LUT & Matrix để C tự quản lý cấp phát (truyền NULL)
        try {
            mhBuildPwl.invokeExact(
                    tblSeg,
                    customSettings.kG(),
                    fixedSettings.lExp(),
                    0.0f,
                    customSettings.pwlUMax(),
                    MemorySegment.NULL, // m_lut_buf -> C tự cấp phát
                    MemorySegment.NULL, // b_lut_buf -> C tự cấp phát
                    segs,
                    customSettings.useErosionMatrixMode() ? width : 0,
                    customSettings.useErosionMatrixMode() ? height : 0,
                    MemorySegment.NULL, // m_diag_buf -> C tự cấp phát
                    MemorySegment.NULL, // b_vec_buf  -> C tự cấp phát
                    customSettings.pwlEnabled(),
                    customSettings.useErosionMatrixMode(),
                    customSettings.pwlClampAboveUMax(),
                    customSettings.pwlZeroOnNonPositiveU()
            );
            return tblSeg;
        } catch (Throwable t) {
            throw new RuntimeException("Failed to build erosion PWL table via FFI", t);
        }
    }

    private MemorySegment setupExnerSor(NativeSession session, int width, int height, float dx) {
        if (!customSettings.exnerEnabled()) {
            return MemorySegment.NULL;
        }
        Arena arena = session.arena();
        MemorySegment sysSeg = arena.allocate(HV_EXNER_SOR_SYSTEM_LAYOUT);

        try {
            mhInitExnerSor.invokeExact(
                    sysSeg,
                    width,
                    height,
                    dx,
                    customSettings.dt(),
                    fixedSettings.lambda(),
                    customSettings.kT(),
                    MemorySegment.NULL, // c_east  -> C tự cấp phát
                    MemorySegment.NULL, // c_west  -> C tự cấp phát
                    MemorySegment.NULL, // c_north -> C tự cấp phát
                    MemorySegment.NULL, // c_south -> C tự cấp phát
                    MemorySegment.NULL, // rhs     -> C tự cấp phát
                    customSettings.exnerEnabled(),
                    customSettings.useExnerMatrixMode(),
                    customSettings.sorIters(),
                    customSettings.omegaSor(),
                    customSettings.flowYawRad(),
                    fixedSettings.gradEps(),
                    fixedSettings.degEps(),
                    MemorySegment.NULL,
                    MemorySegment.NULL,
                    MemorySegment.NULL,
                    MemorySegment.NULL
            );
            return sysSeg;
        } catch (Throwable t) {
            throw new RuntimeException("Failed to initialize HvExnerSorSystem via FFI", t);
        }
    }

    private MemorySegment setupElaMask(NativeSession session, int width, int height) {
        if (!customSettings.elaEnabled()) {
            return MemorySegment.NULL;
        }
        Arena arena = session.arena();
        MemorySegment sysSeg = arena.allocate(HV_ELA_MASK_SYSTEM_LAYOUT);

        try {
            mhInitElaMask.invokeExact(
                    sysSeg,
                    width,
                    height,
                    MemorySegment.NULL, // mat_mask_buf -> C tự cấp phát
                    customSettings.elaEnabled(),
                    customSettings.useElaMatrixMode(),
                    customSettings.elaClamp01(),
                    customSettings.zEla(),
                    customSettings.elaDelta(),
                    fixedSettings.minDelta(),
                    customSettings.elaMaskScale(),
                    customSettings.elaPhaseYawRad(),
                    MemorySegment.NULL,
                    MemorySegment.NULL
            );
            return sysSeg;
        } catch (Throwable t) {
            throw new RuntimeException("Failed to initialize HvElaMaskSystem via FFI", t);
        }
    }

    private MemorySegment setupLateralOd(NativeSession session, int width, int height, float dx) {
        if (!customSettings.lateralEnabled()) {
            return MemorySegment.NULL;
        }
        Arena arena = session.arena();
        MemorySegment sysSeg = arena.allocate(HV_LATERAL_OD_SYSTEM_LAYOUT);

        try {
            mhInitLateralOd.invokeExact(
                    sysSeg,
                    width,
                    height,
                    dx,
                    customSettings.dt(),
                    MemorySegment.NULL, // e_lat_out -> C tự xử lý
                    MemorySegment.NULL, // e_od_out  -> C tự xử lý
                    MemorySegment.NULL, // lap_z     -> C tự xử lý
                    customSettings.lateralEnabled(),
                    customSettings.lateralApplyIceMask(),
                    customSettings.lateralScaleByDt(),
                    customSettings.kLat(),
                    customSettings.kOd(),
                    customSettings.maxDzPerStep(),
                    customSettings.minBedZ()
            );
            return sysSeg;
        } catch (Throwable t) {
            throw new RuntimeException("Failed to initialize HvLateralOdSystem via FFI", t);
        }
    }

    private int execSession(NativeSession session, int opCode) {
        try {
            return (int) mhExec.invokeExact(session.ffiCtxPtr(), opCode);
        } catch (Throwable t) {
            throw new RuntimeException("hv_ffi_exec failed for opCode=" + opCode, t);
        }
    }

    public List<TileOutput> runPrecompute(List<TileSpec> tiles) throws InterruptedException, ExecutionException {
        Objects.requireNonNull(tiles, "tiles");
        if (tiles.isEmpty()) {
            return List.of();
        }

        List<Future<TileOutput>> futures = new ArrayList<>(tiles.size());
        for (TileSpec spec : tiles) {
            Callable<TileOutput> task = () -> executeSingleTile(spec);
            futures.add(virtualIoExecutor.submit(task));
        }

        List<TileOutput> results = new ArrayList<>(tiles.size());
        ExecutionException firstFailure = null;
        for (Future<TileOutput> f : futures) {
            try {
                results.add(f.get());
            } catch (ExecutionException ex) {
                if (firstFailure == null) {
                    firstFailure = ex;
                }
            }
        }
        if (firstFailure != null) {
            for (Future<TileOutput> f : futures) {
                f.cancel(true);
            }
            throw firstFailure;
        }
        return results;
    }

    private TileOutput executeSingleTile(TileSpec spec) throws Exception {
        TileInputData input = tileLoader.load(spec);
        int cells = spec.cellCount();

        arenaPermits.acquire();
        try {
            NativeSession session = openSession(
                    spec.width(),
                    spec.height(),
                    customSettings.picardIters(),
                    customSettings.dt(),
                    MemorySegment.NULL,
                    MemorySegment.NULL,
                    0L
            );
            try {
                // Java chỉ cấp phát các mảng Input / Output thật sự cần trao đổi với C
                MemorySegment zSeg       = session.allocateAlignedFloats(cells);
                MemorySegment hCurrSeg   = session.allocateAlignedFloats(cells);
                MemorySegment slopeSeg   = session.allocateAlignedFloats(cells);
                MemorySegment erosionSeg = session.allocateAlignedFloats(cells);
                MemorySegment fluxSeg    = session.allocateAlignedFloats(cells);

                copyToSeg(input.baseElevationZ(), zSeg, cells);
                copyToSeg(input.initIceThicknessH(), hCurrSeg, cells);

                slopeSeg.fill((byte) 0);
                erosionSeg.fill((byte) 0);
                fluxSeg.fill((byte) 0);

                // Thiết lập các con trỏ vào struct thông qua VarHandle cố định
                MemorySegment eqSeg = session.eqSeg();
                VH_EQ_Z.set(eqSeg, 0L, zSeg);
                VH_EQ_H_CURR.set(eqSeg, 0L, hCurrSeg);
                VH_EQ_SLOPE_S.set(eqSeg, 0L, slopeSeg);
                VH_EQ_EROSION_E.set(eqSeg, 0L, erosionSeg);
                VH_EQ_FLUX_Q.set(eqSeg, 0L, fluxSeg);

                // Các buffer scratch (h_next, d_curr, d_next, u_sliding, lap_rhs_z) do C quản lý!
                // Java không cần cấp phát và truyền sang C -> đặt NULL để C tự cấp phát và giải phóng!
                VH_EQ_H_NEXT.set(eqSeg, 0L, MemorySegment.NULL);
                VH_EQ_D_CURR.set(eqSeg, 0L, MemorySegment.NULL);
                VH_EQ_D_NEXT.set(eqSeg, 0L, MemorySegment.NULL);
                VH_EQ_U_SLIDING.set(eqSeg, 0L, MemorySegment.NULL);
                VH_EQ_LAP_RHS_Z.set(eqSeg, 0L, MemorySegment.NULL);
                VH_EQ_MASK_M.set(eqSeg, 0L, MemorySegment.NULL);
                VH_EQ_AREA_A.set(eqSeg, 0L, MemorySegment.NULL);

                applySettingsAndSolver(session, spec.dx(), spec.width(), spec.height());

                int status = execSession(session, OP_GLACIAL_STEP);
                if (status != 0) {
                    throw new IllegalStateException("hv_ffi_exec failed with status=" + status);
                }

                float[] outZ = copyFromSeg(zSeg, cells);
                float[] outH = copyFromSeg(hCurrSeg, cells);
                float[] outS = copyFromSeg(slopeSeg, cells);
                float[] outE = copyFromSeg(erosionSeg, cells);
                float[] outQ = copyFromSeg(fluxSeg, cells);

                GlacialWriteBack.GlacialTile wb = GlacialWriteBack.writeBack(
                        input.targetCells(),
                        spec.width(),
                        spec.height(),
                        outZ,
                        outH,
                        outS,
                        outE,
                        outQ,
                        customSettings.seaLevelY(),
                        customSettings.minIceCutoff()
                );

                TileOutput out = new TileOutput(
                        spec,
                        wb.cells(),
                        wb.iceThickness(),
                        wb.iceTopY(),
                        wb.waterSurfaceY()
                );
                tileWriter.onReadyForGen(out);
                return out;
            } finally {
                closeSession(session);
            }
        } finally {
            arenaPermits.release();
        }
    }

    @Override
    public void apply(Tile map, int regionX, int regionZ, int iterationsPerChunks) {
        if (map == null) {
            return;
        }
        Size size = map.getBlockSize();
        int width = size.total();
        int height = size.total();
        if (width <= 0 || height <= 0) {
            return;
        }

        TileSpec spec = new TileSpec(
                regionX,
                regionZ,
                map.getBlockX(),
                map.getBlockZ(),
                width,
                height,
                1.0f
        );

        try {
            runPrecompute(List.of(spec));
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        } catch (ExecutionException e) {
            throw new RuntimeException("GlacialHV filter failed", e.getCause() != null ? e.getCause() : e);
        }
    }

    private static void copyToSeg(float[] src, MemorySegment dst, int expectedLen) {
        dst.fill((byte) 0);
        if (src == null || src.length == 0) {
            return;
        }
        int len = Math.min(src.length, expectedLen);
        MemorySegment.copy(src, 0, dst, ValueLayout.JAVA_FLOAT, 0, len);
    }

    private static float[] copyFromSeg(MemorySegment src, int len) {
        float[] out = new float[len];
        MemorySegment.copy(src, ValueLayout.JAVA_FLOAT, 0, out, 0, len);
        return out;
    }

    @Override
    public void close() {
        virtualIoExecutor.shutdown();
        try {
            if (!virtualIoExecutor.awaitTermination(30, TimeUnit.SECONDS)) {
                virtualIoExecutor.shutdownNow();
            }
        } catch (InterruptedException e) {
            virtualIoExecutor.shutdownNow();
            Thread.currentThread().interrupt();
        }
    }
}
