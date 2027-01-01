#include "Combat/CombatBattle.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"

void ACombatBattleSimulation::ClearVehicleDisplay()
{
    for(auto& Part:VehicleParts)if(Part)Part->DestroyComponent();
    VehicleParts.Reset();
    VehicleInstances.Reset();
}

// The support prototypes share a chassis. Render all machines in batches by
// shape and finish. No mesh component participates in simulation collision.
void ACombatBattleSimulation::PresentVehicles(float Alpha)
{
    using Role=ECombatVehicleRole;
    if(State.Vehicles.IsEmpty() || IsRunningDedicatedServer() || IsRunningCommandlet())return;
    enum Finish { Rubber, Steel, Plate, Blue, Red, Glass, Amber, Flash, Count };
    const FLinearColor Paint[Count]={
        {.021f,.027f,.034f},{.086f,.123f,.132f},{.165f,.208f,.19f},{.022f,.195f,.54f},
        {.63f,.07f,.045f},{.021f,.060f,.085f},{.84f,.39f,.09f},{4.f,2.f,.48f}};
    if(VehicleParts.IsEmpty())
    {
        VehicleParts.SetNum(Count*2);
        VehicleInstances.SetNum(Count*2);
        auto* Box=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
        auto* Drum=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
        auto* Surface=LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
        for(int Index=0;Index<VehicleParts.Num();++Index)
        {
            const int Color=Index%Count;
            auto* Mesh=NewObject<UInstancedStaticMeshComponent>(this);
            Mesh->SetMobility(EComponentMobility::Movable);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetGenerateOverlapEvents(false);
            Mesh->SetCanEverAffectNavigation(false);
            Mesh->SetCastShadow(Color!=Flash);
            Mesh->SetStaticMesh(Index>=Count?Drum:Box);
            Mesh->RegisterComponent();
            if(auto* M=Mesh->CreateDynamicMaterialInstance(0,Surface))
            {
                M->SetVectorParameterValue(TEXT("Color"),Paint[Color]);
                M->SetScalarParameterValue(TEXT("Roughness"),Color==Glass?.15f:Color==Plate?.55f:.74f);
            }
            VehicleParts[Index]=Mesh;
        }
    }
    for(auto& Batch:VehicleInstances)Batch.Reset();
    for(const auto& V:State.Vehicles)
    {
        const auto At=FMath::Lerp(V.Previous,V.Foot,double(Alpha));
        const FQuat Heading=FRotator(0,V.Yaw,0).Quaternion();
        const auto Look=(V.Aim-At-FVector(0,0,123)).GetSafeNormal();
        const auto Team=V.Active()?(V.Spec.Team?Red:Blue):Rubber;
        auto Part=[&](FVector Offset,FVector Extent,Finish Color,FRotator Rotation=FRotator::ZeroRotator,bool Round=false)
        {
            VehicleInstances[Color+(Round?Count:0)].Emplace(
                Heading*Rotation.Quaternion(),At+Heading.RotateVector(Offset),Extent*.01);
        };
        Part({0,0,45},{195,108,40},Steel);
        Part({0,0,69},{164,104,25},Plate);
        Part({87,0,63},{38,107,18},Plate,FRotator(-33,0,0));
        Part({-85,0,64},{32,107,19},Plate,FRotator(36,0,0));
        Part({98,0,43},{8,98,11},Rubber);
        // Welded guards, suspension and high-visibility bands.
        for(int Side:{-1,1})
        {
            Part({0,Side*62.,36},{196,26,41},Rubber);
            Part({0,Side*62.,63},{214,34,8},Steel);
            Part({0,Side*62.,6},{176,25,8},Rubber);
            for(int End:{-1,1})
            {
                Part({End*94.,Side*62.,20},{40,25,8},Rubber,FRotator(End*45.,0,0));
                Part({End*77.,Side*62.,68},{24,33,4},Team);
                Part({End*95.,Side*40.,57},{12,17,11},Rubber);
                Part({End*102.,Side*40.,57},{3,13,6},End>0?Amber:Red);
            }
            Part({-22,Side*52.,76},{76,4,14},Team);
            Part({0,Side*78.,59},{147,3,8},Plate);
            for(int I=0;I<5;++I)
            {
                const FVector Axle(-81.+I*40.5,Side*72.,I==0 || I==4?35.:29.);
                Part(Axle,{43.,43.,15.},Rubber,FRotator(0,0,90),true);
                Part(Axle+FVector(0,Side*8.,0),{30.,30.,4.},Steel,FRotator(0,0,90),true);
                Part(Axle+FVector(0,Side*11.,0),{14.,14.,3.},Plate,FRotator(0,0,90),true);
                Part(Axle+FVector(0,Side*13.,0),{13.,2.,4.},Rubber,FRotator(V.Travel*2.67,0,0));
            }
        }
        if(!V.Active())
        {
            Part({0,0,86},{157,108,28},Rubber,FRotator(-8.,0.,0.));
            continue;
        }
        // Aerial and radiator occupy the same rear module on both weapon and sensor platforms.
        Part({-66,-42,122},{2,2,92},Rubber,FRotator(-6,0,0),true);
        Part({-66,-42,88},{9,9,16},Steel,FRotator::ZeroRotator,true);
        if(V.Spec.Role==Role::Supply)
        {
            for(int I:{-1,0,1})
            {
                Part({I*49.,0,104},{46,97,40},Steel);
                Part({I*49.,0,126},{49,100,6},Plate);
                for(int Side:{-1,1})
                {
                    Part({I*49.,Side*31.,129},{48,7,3},Team);
                    Part({I*49.,Side*49.,111},{15,4,12},Rubber);
                }
            }
        }
        else if(V.Spec.Role==Role::Recon)
        {
            Part({0,0,99},{67,67,28},Steel,FRotator::ZeroRotator,true);
            Part({0,0,132},{11,11,80},Rubber,FRotator::ZeroRotator,true);
            const auto Dir=Heading.UnrotateVector(Look);
            Part({0,0,175},{41,37,27},Team,Dir.Rotation());
            Part(FVector(0,0,175)+Dir*22.,{9,23,16},Glass,Dir.Rotation());
            Part({0,0,155},{58,58,5},Steel,FRotator::ZeroRotator,true);
        }
        else
        {
            for(int I=0;I<6;++I)Part({-69.+I*5.,0,84},{3,63,4},Rubber);
            const FVector Dir=Heading.UnrotateVector(Look);
            const FRotator Aim=Dir.Rotation();
            const FVector Pivot(0,0,123);
            Part({0,0,92},{87,87,25},Steel,FRotator::ZeroRotator,true);
            Part({0,0,104},{83,83,9},Team,FRotator::ZeroRotator,true);
            Part(Pivot,{63,54,29},Plate,Aim);
            Part(Pivot+Aim.RotateVector(FVector(4,0,18)),{45,39,9},Steel,Aim);
            Part(Pivot+Aim.RotateVector(FVector(23,0,17)),{9,31,7},Glass,Aim);
            Part(Pivot+Aim.RotateVector(FVector(0,28,2)),{48,7,18},Team,Aim);
            Part(Pivot+Aim.RotateVector(FVector(0,-28,2)),{48,7,18},Team,Aim);
            const auto Tube=FRotationMatrix::MakeFromZ(Dir).Rotator();
            Part(Pivot+Dir*46.,{16,16,36},Steel,Tube,true);
            Part(Pivot+Dir*83.,{8,8,68},Rubber,Tube,true);
            Part(Pivot+Dir*116.,{12,12,13},Steel,Tube,true);
            if(State.Time-V.LastShot<.052f)
            {
                const FVector Line=Heading.UnrotateVector(V.LastImpact-At)-Pivot;
                Part(Pivot+Line*.5,{Line.Size(),1.4,1.4},Flash,Line.Rotation());
                Part(Pivot+Dir*129.,{23,13,13},Flash,Aim);
            }
        }
    }
    for(int Index=0;Index<VehicleParts.Num();++Index)
    {
        auto* Mesh=VehicleParts[Index].Get();
        auto& Poses=VehicleInstances[Index];
        if(Poses.IsEmpty()){Mesh->SetVisibility(false);continue;}
        if(Mesh->GetInstanceCount()!=Poses.Num())
        {
            Mesh->ClearInstances();
            Mesh->AddInstances(Poses,false,true,false);
        }
        else Mesh->BatchUpdateInstancesTransforms(0,Poses,true,true,true);
        Mesh->SetVisibility(true);
    }
}
