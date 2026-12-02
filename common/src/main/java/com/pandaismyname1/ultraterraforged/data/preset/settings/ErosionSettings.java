package com.pandaismyname1.ultraterraforged.data.preset.settings;

import com.mojang.serialization.Codec;
import com.mojang.serialization.codecs.RecordCodecBuilder;
import com.pandaismyname1.ultraterraforged.world.worldgen.advanced.GlacialHV;
import net.minecraft.client.model.animal.fish.PufferfishBigModel;
import net.minecraft.world.entity.animal.fish.Cod;

public class ErosionSettings {
    public static final Codec<ErosionSettings> CODEC = RecordCodecBuilder.create( instance -> instance.group(
            Fluvial.CODEC.fieldOf("fluvial").forGetter((o) -> o.fluvial),
            GlacialHV.CODEC.fieldOf("glacialhv").forGetter((o) -> o.glacialhv)
    ).apply(instance, ErosionSettings::new));

    public Fluvial fluvial;
    public GlacialHV GlacialHV;

    public ErosionSettings(Fluvial fluvial, GlacialHV glacialhv) {
        this.fluvial = fluvial;
        this.glacialhv = glacialhv;
    }

    public ErosionSettings copy() {
        return new ErosionSettings(this.fluvial.copy(), this.glacialhv.copy());
    }

    public static class Fluvial {
        public static final Codec<Fluvial> CODEC = RecordCodecBuilder.create(instance -> instance.group(
                Codec.FLOAT.fieldOf("transpotCoef").forGetter(o -> o.transpotCoef),
                Codec.FLOAT.fieldOf("depositRate").forGetter(o -> o.depositRate),
                Codec.FLOAT.fieldOf("diffusionD").forGetter(o -> o.diffusionD),
                Codec.FLOAT.fieldOf("maxDrainage").forGetter(o -> o.maxDrainage),
                Codec.FLOAT.optionalFieldOf("maxIncision", 5f).forGetter(o -> o.maxIncision)
        ).apply(instance, Fluvial::new));

        public float transpotCoef;
        public float depositRate;
        public float diffusionD;
        public float maxDrainage;
        public float maxIncision;

        public Fluvial(float tranpotCoef, float depositRate, float diffusionD, float maxDrainage,
                    float maxIncision) {
            this.transpotCoef = transpotCoef;
            this.depositRate = depositRate;
            this.diffusionD = diffusionD;
            this.maxDrainage = maxDrainage;
            this.maxIncision = maxIncision;
        }

        public Fluvial copy() {
            return new Fluvial(this.transpotCoef, this.depositRate, this.diffusionD, this.maxDrainage, this.maxIncision);
        }
    }

    public static class GlacialHV {
        public static final Codec<GlacialHV> CODEC = RecordCodecBuilder.create(instance -> instance.group(

        ).apply(instance, Fluvial::new));

        public GlacialHV() {}

        public GlacialHV copy() {
            return new GlacialHV();
        }
    }
}
