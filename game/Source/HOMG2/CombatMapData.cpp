#include "CombatMapData.h"
#include "Combat/CombatGround.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"

FString UCombatMapData::CheckMap() const
{
    if(!CombatRules || !GroundAtlas || !GroundColour || !FractureAtlas || Finishes.Num()!=6 ||
       !FMath::IsFinite(GroundSpanCm) || GroundSpanCm<=0)return TEXT("Missing map resources or invalid ground span");
    for(const auto& Finish:Finishes)if(!Finish)return TEXT("Missing fracture material");
    if(Structures.IsEmpty())return TEXT("Missing structure bindings");
    TSet<const UStaticMesh*> Bound;
    for(const auto& B:Structures)
    {
        if(!B.Mesh || Bound.Contains(B.Mesh.Get()) || B.Kind>ECombatStructure::Cable ||
           !FMath::IsFinite(B.Size) || B.Size<=0 || B.Size>10000)return TEXT("Invalid or duplicate structure binding");
        Bound.Add(B.Mesh.Get());
        uint64 Mask=0;
        for(int32 Slot:B.WallSlots)
        {
            if(Slot<0 || Slot>=64 || !B.Mesh->GetStaticMaterials().IsValidIndex(Slot) || (Mask & (uint64(1)<<Slot)))
                return FString::Printf(TEXT("Invalid wall slot on %s"),*B.Mesh->GetName());
            Mask|=uint64(1)<<Slot;
        }
    }
    int32 Total=0;
    for(const auto& P:Placements)
    {
        if(!P.Mesh || !Bound.Contains(P.Mesh.Get()) || P.CenterMeters.ContainsNaN() || P.CenterMeters.Size()>100000 ||
           !FMath::IsFinite(P.Yaw) || FMath::Abs(P.Yaw)>3600 || !(P.ScaleX>0 && P.ScaleX<=100) ||
           !(P.SpacingMeters>0 && P.SpacingMeters<=1000) || P.Sections<1 || P.Sections>256)
            return TEXT("Invalid placement or missing explicit binding");
        Total+=P.Sections;
        if(Total>4096)return TEXT("Too many prop instances");
    }
    return CombatRules->CheckRules();
}

FCombatStructureProfile UCombatMapData::Profile(const UStaticMesh& Mesh) const
{
    for(const auto& B:Structures)
    {
        if(B.Mesh.Get()!=&Mesh)continue;
        FCombatStructureProfile Result{B.Kind,B.Size};
        for(int32 Slot:B.WallSlots)Result.WallMaterials|=uint64(1)<<Slot;
        return Result;
    }
    return {};
}
