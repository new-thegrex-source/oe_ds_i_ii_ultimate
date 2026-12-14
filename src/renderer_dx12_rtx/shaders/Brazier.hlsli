float FireNoise(float3 p)
{
    float3 cell = floor(p);
    float3 f = frac(p);
    f = f*f*(3-2*f);
    uint4 x = asuint(int(cell.x)) + uint4(0,1,0,1);
    uint4 y = asuint(int(cell.y)) + uint4(0,0,1,1);
    uint4 corners = x*1597334677u ^ y*3812015801u;
    uint4 lo = corners ^ (asuint(int(cell.z))*2798796415u);
    uint4 hi = corners ^ ((asuint(int(cell.z))+1u)*2798796415u);
    lo = (lo ^ (lo >> 16))*2246822519u;
    hi = (hi ^ (hi >> 16))*2246822519u;
    float4 v = lerp(float4(lo), float4(hi), f.z) * (1.0/4294967296.0);
    float2 w = lerp(v.xz,v.yw,f.x);
    return lerp(w.x,w.y,f.y);
}

float3 BrazierLight(float3 background, float3 eye, float3 dir, float distanceToHit)
{
    float3 inv = (1-2*float3(dir<0)) / max(abs(dir),1e-6);
    float3 radiance = 0;
    float transmission = 1;
    [loop] for (int i=0; i<(int)brazierCount; ++i) {
        float4 lamp = braziers[i];
        bool camp = lamp.w < 0;
        float scale = abs(lamp.w);
        float3 o = (eye-lamp.xyz)/scale;
        // Both flame types use the same local volume. A campfire spreads
        // sideways from a bed of coals, the brazier starts inside its cup.
        float extent = camp ? 10.5 : 8;
        float3 a = (float3(-extent,-extent,0)-o)*inv;
        float3 b = (float3(extent,extent,30)-o)*inv;
        float3 nearT = min(a,b), farT = max(a,b);
        float start = max(0,max(max(nearT.x,nearT.y),nearT.z));
        float end = min(distanceToHit/scale,min(min(farT.x,farT.y),farT.z));
        if (end <= start) continue;
        float t = fireTime + 17*frac(dot(lamp.xyz,float3(.0193,.0371,.0713)));
        float steps = clamp(ceil((end-start)*1.25), 6, 32);
        float stepSize = (end-start)/steps;
        float3 p = o + dir*(start+.5*stepSize);
        float height = 22 + 1.4*sin(5.4*t) + .75*sin(10.9*t);
        float heat = 0;
        float halo = 0;
        float coals = 0;
        [loop] for (int j=0; j<(int)steps; ++j, p+=dir*stepSize) {
            float z = saturate(p.z/height);
            float2 center = float2(sin(t*4.1-z*6.7)+.42*sin(t*8-z*12),cos(t*3.2-z*6))*z*1.9;
            float2 q = p.xy-center;
            float r2 = dot(q,q);
            if (r2 > (camp ? 86 : 48)) continue;
            float3 flow = float3(q*.43, p.z*.21-t*3.5);
            float twist = FireNoise(flow*.61)-.5;
            q += float2(twist,-twist*.72)*(1.7+z*4.1);
            flow.xy += float2(twist,twist*.53)*1.85;
            float turbulence = FireNoise(flow) + .43*FireNoise(flow*2.15 + float3(0,0,-t)) + .19*FireNoise(flow*4.4);
            float radial = length(q);
            float field = (camp ? 5.65 - 6.3*z : 4.1 - 4.6*z) - radial + (turbulence-.87)*(4.7+z*3.3);
            if (camp) {
                // Fold the plume into distinct tongues above the fuel.
                field -= 1.45*abs(sin(q.x*1.6+twist*3.5)*sin(q.y*1.4+z*3.5));
                coals += saturate(7.5-radial)*saturate(1.25-p.z)*FireNoise(p*2.3)*stepSize;
            }
            float density = saturate(.38+field) * (1-smoothstep(.72,1,z));
            heat += density * stepSize * (.62+.38*turbulence);
            halo += exp2(-.07*r2-5*z*z) * stepSize;
        }
        float3 fire = float3(1.42,.97,.56)*(1-exp2(-heat*float3(1.5,.39,.125)));
        fire += float3(.04,.1,.31)*smoothstep(4,9,heat);
        fire += float3(.035,.013,.002)*halo + float3(1.6,.38,.04)*coals;
        [loop] for (int s=0; s<(camp ? 9 : 3); ++s) {
            float life = frac(t*.87+.38197*s);
            float angle = 2.4*s + 3*floor(t*.87+.38197*s) + life*2;
            float3 ember = float3(float2(cos(angle),sin(angle))*(2.5+life*3),6+23*life);
            float3 delta = o+dir*clamp(dot(ember-o,dir),start,end)-ember;
            fire += float3(1,.48,.08)*exp2(-55*dot(delta.xy,delta.xy)-9*delta.z*delta.z)*sin(3.14159*life);
        }
        radiance += fire;
        transmission *= exp2(-heat*.91-coals);
    }
    return background*transmission + radiance/sceneExposure;
}
