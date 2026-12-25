#include "Combat/CombatDestruction.h"
#include "Combat/CombatGround.h"
#include "Combat/CombatTypes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ConstructorHelpers.h"

namespace CombatFracture
{
#include "CombatFracture.inl"
using EKind=ECombatStructure;
using FProc=TWeakObjectPtr<UProceduralMeshComponent>;
enum EFinish { Stone, Wood, Iron, Plaster, Roof, Brick };
#include "CombatMasonry.inl"
#include "CombatWallFall.inl"

struct FPart
{
    TWeakObjectPtr<UStaticMeshComponent> Source;
    int32 Index=INDEX_NONE, Building=INDEX_NONE, Trunk=INDEX_NONE;
    FTransform Pose;
    FBox Box=FBox(ForceInit);
    FCombatStructureProfile Profile;
    ECollisionEnabled::Type Collision=ECollisionEnabled::NoCollision;
    FProc Patch;
    float Damage=0;
    bool Gone=false;
    TArray<int32> PatchSlots;
    TArray<FWallSite> Walls;

    void Show(bool Visible)
    {
        if(!Source.IsValid())return;
        if(Index>=0)
        {
            // Keep indices stable for the camera and for a round reset.
            FTransform T=Pose;
            if(!Visible){T.AddToTranslation(FVector(0,0,-9000));T.SetScale3D(FVector(.001));}
            CastChecked<UInstancedStaticMeshComponent>(Source.Get())->UpdateInstanceTransform(Index,T,true,true,true);
        }
        else
        {
            Source->SetVisibility(Visible);
            Source->SetCollisionEnabled(Visible?Collision:ECollisionEnabled::NoCollision);
        }
    }
};

struct FHouse
{
    TArray<int32> Members;
    FTransform Pose;
    FBox Local=FBox(ForceInit);
    double Support=0;
    bool Down=false;
};

struct FDebris
{
    FProc Mesh;
    FVector Pivot,Drift,Axis;
    double Angle,Drop,Lift;
    float Start,Duration;
    bool Discard;
    bool LocalPivot=false;
    bool Solid=false;
};

struct FTreeFall
{
    int32 Part;
    FQuat Turn;
    float Start,Duration;
    FVector Rest;
};

struct FRuin
{
    FProc Mesh;
    FBox Box;
    float Damage=0;
};

static bool Closest(const FSections& Mesh,FVector Origin,FVector& Point,double& Distance,double Floor,FVector& Normal)
{
    double Best=FMath::Square(Distance);
    bool Found=false;
    for(const auto& Pair:Mesh)
    {
        const auto& S=Pair.Value;
        if(S.SectionLocalBox.ComputeSquaredDistanceToPoint(Origin)>Best)continue;
        const auto& V=S.ProcVertexBuffer;
        const auto& Id=S.ProcIndexBuffer;
        for(int J=0;J<Id.Num();J+=3)
        {
            const auto& A=V[Id[J]];const auto& B=V[Id[J+1]];const auto& C=V[Id[J+2]];
            if(FMath::Max3(A.Position.Z,B.Position.Z,C.Position.Z)<=Floor)continue;
            const FVector P=FMath::ClosestPointOnTriangleToPoint(Origin,A.Position,B.Position,C.Position);
            const double D=FVector::DistSquared(P,Origin);
            if(D>=Best)continue;
            Best=D;Point=P;Found=true;
            Normal=A.Normal.GetSafeNormal();
            // The convex shell has outward normals. An embedded explosive
            // can lie inside it, and must not invert the cut toward free air.
        }
    }
    Distance=FMath::Sqrt(Best);
    return Found;
}

static void Carve(FSections& Sections,const FCut& Cut,double Floor,FSections* Detached=nullptr)
{
    FSection Outside,Reveal;
    for(auto& Pair:Sections)
    {
        FSection Inside;
        Subtract(Pair.Value,Cut,Floor,Outside,Inside,Reveal);
        if(Detached && Inside.ProcIndexBuffer.Num())Detached->Add(Pair.Key,MoveTemp(Inside));
    }
    if(!Outside.ProcIndexBuffer.IsEmpty())Sections.Add(-1000-Sections.Num(),MoveTemp(Outside));
    if(Detached && Reveal.ProcIndexBuffer.Num())Detached->Add(-3000-Sections.Num(),MoveTemp(Reveal));
}
}

using namespace CombatFracture;

struct FCombatDestructionState
{
    AActor* Owner=nullptr;
    TArray<FPart> Parts;
    TArray<FHouse> Houses;
    TArray<FProc> Remains;
    TMap<const UInstancedStaticMeshComponent*,TMap<int32,FProc>> Cutaways;
    TArray<FDebris> Motion;
    TArray<FWallBatch> Crumbling;
    TArray<FTreeFall> Falls;
    TArray<FRuin> Ruins;
    TSet<int32> Modified;
    TMap<const UInstancedStaticMeshComponent*,TSet<int32>> Felled;
    TWeakObjectPtr<UInstancedStaticMeshComponent> Trunks;
    TArray<FTransform> Upright;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Logs;
    TMap<FIntPoint,TArray<int32>> Grid;
    TArray<int32> LargeMeshes;
    TArray<TWeakObjectPtr<UMaterialInterface>> Finishes;
    const UCombatGroundData* Data=nullptr;
    bool Trace=false;

    static FIntPoint Cell(FVector P)
    {
        return FIntPoint(FMath::FloorToInt(P.X/1200.),FMath::FloorToInt(P.Y/1200.));
    }

    FSections Geometry(const FPart& Part) const
    {
        // Reuse the last actual cut, never reapply the entire damage history.
        // The component already retains CPU sections, including the reveals.
        if(Part.Patch.IsValid())
        {
            FSections Current;
            for(int I=0;I<Part.PatchSlots.Num();++I)
                if(const auto* Section=Part.Patch->GetProcMeshSection(I))Current.Add(Part.PatchSlots[I],*Section);
            return Current;
        }
        const auto* Model=Data->Sources.Find(Part.Source->GetStaticMesh()->GetFName());
        if(!Model)return {};
        return Read(*Model,Part.Pose);
    }

    void Replace(int Id,FSections& Model)
    {
        auto& P=Parts[Id];
        Modified.Add(Id);
        P.Show(false);
        if(P.Patch.IsValid())P.Patch->DestroyComponent();
        Model.GenerateKeyArray(P.PatchSlots);
        P.Patch=Publish(P.Source->GetOwner(),Model,[&](int Slot){return Surface(P,Slot);},
            P.Collision!=ECollisionEnabled::NoCollision,TEXT("Combat.Breach"));
        if(P.Patch.IsValid() && P.Source->ComponentHasTag(UCombatDestructionComponent::WallTag()))
            P.Patch->ComponentTags.AddUnique(UCombatDestructionComponent::WallTag());
        if(P.Patch.IsValid() && P.Source->ComponentHasTag(TEXT("Combat.Timber")))
            P.Patch->ComponentTags.AddUnique(TEXT("Combat.Timber"));
        if(P.Patch.IsValid() && P.Source->ComponentHasTag(TEXT("Combat.Metal")))
            P.Patch->ComponentTags.AddUnique(TEXT("Combat.Metal"));
    }

    UMaterialInterface* Surface(const FPart& Part,int Slot) const
    {
        return Slot<0?Finishes[Brick].Get():Part.Source->GetMaterial(Slot);
    }

    UProceduralMeshComponent* Debris(FSections& Pieces,bool Solid)
    {
        auto* Mesh=Publish(Owner,Pieces,[&](int Slot)
            {return Finishes[Slot<0?Brick:FMath::Min(Slot,5)].Get();},Solid,TEXT("Combat.Rubble"));
        if(Mesh)Remains.Add(Mesh);
        return Mesh;
    }

    void Scatter(FVector Centre,FVector Origin,double Floor,int Finish,bool Large,float Now,FRandomStream& R);
    void LaunchBrick(FPart& Source,FBrickPiece& Piece,FRandomStream& R,bool Breach);
    void LaunchDetached(const FSections& Pieces,FVector Pivot,FVector Origin,float Now,FRandomStream& R,
        float Lift=95.f,bool Solid=false);
    void Collapse(int32 HouseId,const FCombatBlast& Blast,FRandomStream& R,const TArray<FCombatFighter>& People,
                  FCombatGeometryChange& Change);
    void Fell(int32 Id,const FCombatBlast& Blast,FRandomStream& R,FCombatGeometryChange& Change);
};

UCombatDestructionComponent::UCombatDestructionComponent()
{
    PrimaryComponentTick.bCanEverTick=false;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder"));
    TrunkShape=Cylinder.Object;
}

void UCombatDestructionComponent::Bind(UCombatGroundData* InAtlas,
    TFunctionRef<FCombatStructureProfile(const UStaticMesh&)> Classify,
    const TArray<TObjectPtr<UMaterialInterface>>& Materials)
{
    if(!ensure(InAtlas && Materials.Num()==6 && TrunkShape))return;
    Atlas=InAtlas;Palette=Materials;
    State=MakeShared<FCombatDestructionState>();
    auto& S=*State;
    S.Owner=GetOwner();
    S.Data=Atlas;
    S.Trace=FParse::Param(FCommandLine::Get(),TEXT("CombatTrace"));
    for(auto Material:Palette)S.Finishes.Add(Material.Get());
    TMap<FIntVector,int32> Groups;
    for(TActorIterator<AActor> It(GetWorld());It;++It)
    {
        TInlineComponentArray<UStaticMeshComponent*> Components(*It);
        for(auto* Mesh:Components)
        {
            if(!Mesh->GetStaticMesh() || !Mesh->IsVisible())continue;
            const auto Profile=Classify(*Mesh->GetStaticMesh());
            if(Profile.Type==EKind::Ignore)continue;
            if(Profile.Type==EKind::Building || Profile.Type==EKind::Masonry)
                Mesh->ComponentTags.AddUnique(WallTag());
            if(Profile.Type==EKind::Timber || Profile.Type==EKind::Tree)
                Mesh->ComponentTags.AddUnique(TEXT("Combat.Timber"));
            if(Profile.Type==EKind::Metal || Profile.Type==EKind::Vehicle || Profile.Type==EKind::Fixture)
                Mesh->ComponentTags.AddUnique(TEXT("Combat.Metal"));
            auto* Layer=Cast<UInstancedStaticMeshComponent>(Mesh);
            if(Layer && (Profile.Type==EKind::Masonry || Profile.Type==EKind::Timber) &&
                Mesh->GetStaticMesh()->GetBodySetup() && Mesh->GetCollisionEnabled()==ECollisionEnabled::NoCollision)
            {
                Mesh->SetCollisionProfileName(TEXT("BlockAll"));
                Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            }
            const int32 Count=Layer?Layer->GetInstanceCount():1;
            for(int I=0;I<Count;++I)
            {
                FTransform T=Mesh->GetComponentTransform();
                if(Layer && !Layer->GetInstanceTransform(I,T,true))continue;
                const int Id=S.Parts.Num();
                auto& P=S.Parts.AddDefaulted_GetRef();
                P.Source=Mesh;P.Pose=T;P.Index=Layer?I:INDEX_NONE;
                P.Profile=Profile;P.Collision=Mesh->GetCollisionEnabled();
                const FBox Local=Mesh->GetStaticMesh()->GetBoundingBox();
                P.Box=Local.TransformBy(T);
                if(Profile.Type==EKind::Tree)
                {
                    const double Radius=Profile.Size*T.GetScale3D().X;
                    const double Length=Local.Max.Z*T.GetScale3D().Z*.64;
                    const FVector Base=T.GetLocation();
                    const FVector End=Base+T.GetRotation().GetAxisZ()*Length;
                    P.Box=(FBox(Base,Base)+End).ExpandBy(Radius);
                    P.Trunk=S.Upright.Add(FTransform(T.GetRotation(),(Base+End)*.5,
                        FVector(Radius*.02,Radius*.02,Length*.01)));
                }
                if(Profile.Type==EKind::Building)
                {
                    const FIntVector Key=FIntVector(T.GetLocation());
                    if(!Groups.Contains(Key))Groups.Add(Key,S.Houses.AddDefaulted());
                    P.Building=Groups.FindChecked(Key);
                    auto& H=S.Houses[P.Building];
                    H.Members.Add(Id);H.Pose=T;H.Local+=Local;
                }
                const FIntPoint Low=S.Cell(P.Box.Min),High=S.Cell(P.Box.Max);
                if((High.X-Low.X+1)*(High.Y-Low.Y+1)>48)S.LargeMeshes.Add(Id);
                else for(int X=Low.X;X<=High.X;++X)for(int Y=Low.Y;Y<=High.Y;++Y)
                    S.Grid.FindOrAdd(FIntPoint(X,Y)).Add(Id);
            }
        }
    }
    if(!S.Upright.IsEmpty())
    {
        auto* C=NewObject<UInstancedStaticMeshComponent>(GetOwner(),NAME_None,RF_Transient);
        C->SetMobility(EComponentMobility::Movable);
        C->SetStaticMesh(TrunkShape);
        C->SetCanEverAffectNavigation(false);
        C->SetVisibility(false);C->SetCastShadow(false);
        C->SetGenerateOverlapEvents(false);
        C->SetCollisionProfileName(TEXT("BlockAll"));
        C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        C->ComponentTags.Add(TEXT("Combat.Trunk"));
        C->AddInstances(S.Upright,false,true,false);
        C->RegisterComponent();
        S.Trunks=C;
    }
    UE_LOG(LogCombat,Display,TEXT("fracture ready parts=%d buildings=%d trees=%d"),S.Parts.Num(),S.Houses.Num(),S.Upright.Num());
}

// The spectator removes obstructing crowns. Retain the actual lower bark
// geometry while hidden so blocking trunks never turn into invisible cover.
void UCombatDestructionComponent::ShowStem(UInstancedStaticMeshComponent* Layer,int32 Index,bool Visible)
{
    if(!State || !Layer || !Layer->GetStaticMesh())return;
    auto& Group=State->Cutaways.FindOrAdd(Layer);
    if(auto* Existing=Group.Find(Index))
    {
        if(Visible)return;
        if(Existing->IsValid())(*Existing)->DestroyComponent();
        Group.Remove(Index);
        return;
    }
    if(!Visible || IsFelled(Layer,Index))return;
    const auto* Source=Atlas->Sources.Find(Layer->GetStaticMesh()->GetFName());
    FTransform Pose;
    if(!Source || !Layer->GetInstanceTransform(Index,Pose,true))return;
    FSections Stem;
    const auto Tree=Read(*Source,FTransform::Identity);
    for(const auto& Pair:Tree)
    {
        const auto& V=Pair.Value.ProcVertexBuffer;
        const auto& Faces=Pair.Value.ProcIndexBuffer;
        for(int I=0;I<Faces.Num();I+=3)
        {
            const auto& A=V[Faces[I]];const auto& B=V[Faces[I+1]];const auto& C=V[Faces[I+2]];
            if(FMath::Min3(A.Position.Z,B.Position.Z,C.Position.Z)>245. ||
                FMath::Max3(A.Position.SizeSquared2D(),B.Position.SizeSquared2D(),C.Position.SizeSquared2D())>135.*135.)continue;
            Triangle(Stem.FindOrAdd(Pair.Key),A,B,C);
        }
    }
    if(auto* Mesh=Publish(GetOwner(),Stem,[&](int Slot){return Layer->GetMaterial(Slot);},false,TEXT("Combat.Stem")))
    {
        Mesh->SetWorldTransform(Pose);
        Group.Add(Index,Mesh);
    }
}

bool UCombatDestructionComponent::IsFelled(const UInstancedStaticMeshComponent* Grove,int32 Instance) const
{
    if(!State)return false;
    const auto* Set=State->Felled.Find(Grove);
    return Set && Set->Contains(Instance);
}

void FCombatDestructionState::Fell(int32 Id,const FCombatBlast& Blast,FRandomStream& R,FCombatGeometryChange& Change)
{
    auto& P=Parts[Id];
    auto* Grove=CastChecked<UInstancedStaticMeshComponent>(P.Source.Get());
    Felled.FindOrAdd(Grove).Add(P.Index);
    if(auto* Stems=Cutaways.Find(Grove))
    {
        if(auto* Stem=Stems->Find(P.Index);Stem && Stem->IsValid())(*Stem)->DestroyComponent();
        Stems->Remove(P.Index);
    }
    P.Show(true);
    const FVector Base=P.Pose.GetLocation();
    const FVector Up=P.Pose.GetRotation().GetAxisZ();
    FVector Out=(Base-Blast.Origin).GetSafeNormal2D();
    if(Out.IsNearlyZero())Out=FRotator(0,R.FRandRange(0.f,360.f),0).Vector();
    Out=Out.RotateAngleAxis(R.FRandRange(-32.f,32.f),FVector::UpVector);
    const double Length=Upright[P.Trunk].GetScale3D().Z*100.;
    // Choose the freest downhill sector, so trunks don't pass through a wall.
    double Best=-1.e6;
    FVector Direction=Out;
    for(double A:{0.,35.,-35.,75.,-75.,120.,-120.,180.})
    {
        const FVector Axis=Out.RotateAngleAxis(A,FVector::UpVector);
        const FVector Start=Base+FVector(0,0,95)+Axis*60.;
        FHitResult H;
        const bool Blocked=Owner->GetWorld()->LineTraceSingleByChannel(H,Start,Start+Axis*Length,
            ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(FallSpace),true));
        const double Score=(Blocked?H.Distance:Length)-FMath::Abs(A)*1.2;
        if(Score>Best){Best=Score;Direction=Axis;}
    }
    const double Radius=P.Profile.Size*P.Pose.GetScale3D().X;
    const FVector Rest=Base+FVector(0,0,Radius+9.);
    const FQuat Turn=FQuat::FindBetweenNormals(Up,Direction);
    Falls.Add({Id,Turn,Blast.Born,float(R.FRandRange(1.12f,1.76f)),Rest});
    P.Gone=true;
    // The low log blocks low rays but is a step-over object for infantry.
    const FTransform Log(Turn*P.Pose.GetRotation(),Rest+Direction*(Length*.5),
        FVector(Radius*.016,Radius*.016,Length*.01));
    FTransform Removed=Upright[P.Trunk];
    Removed.AddToTranslation(FVector(0,0,-15000));
    Trunks->UpdateInstanceTransform(P.Trunk,Removed,true,true,true);
    auto* Low=NewObject<UStaticMeshComponent>(Owner,NAME_None,RF_Transient);
    Low->SetStaticMesh(Trunks->GetStaticMesh());Low->SetMobility(EComponentMobility::Movable);
    Low->SetWorldTransform(Log);
    Low->SetVisibility(false);Low->SetCastShadow(false);
    Low->SetCanEverAffectNavigation(false);Low->SetGenerateOverlapEvents(false);
    Low->SetCollisionProfileName(TEXT("BlockAll"));
    Low->ComponentTags.Add(TEXT("Combat.Log"));
    Low->RegisterComponent();
    Logs.Add(Low);
    Change.Bounds+=P.Box;
    Change.Bounds+=Rest+Direction*Length;
    Change.Access.Add(Base);
    if(Trace)UE_LOG(LogCombat,Display,TEXT("fracture tree %.2f %.2f"),Base.X*.01,Base.Y*.01);
}

void FCombatDestructionState::Scatter(FVector Centre,FVector Origin,double Floor,int Finish,bool Large,float Now,FRandomStream& R)
{
    const bool Plank=Finish==Wood;
    const int Count=Large?8:4;
    for(int I=0;I<Count;++I)
    {
        const FVector Start=Centre+R.VRand()*R.FRandRange(4.f,38.f);
        FVector Dir=((Centre-Origin).GetSafeNormal2D()+R.VRand()*1.5).GetSafeNormal2D();
        FVector Drift=Dir*R.FRandRange(35.f,Large?295.f:154.f);
        FSections Group;
        const double Width=R.FRandRange(3.f,8.f);
        const FVector Half(Plank?R.FRandRange(21.f,79.f):Width*1.9,Width,Plank?2.6:Width*.8);
        const FQuat Spin=FRotator(R.FRandRange(-3.f,3.f),R.FRandRange(-180.f,180.f),0).Quaternion();
        const int Tint=R.RandRange(93,184);
        Block(Group.FindOrAdd(Finish),Start,Half,Spin,FColor(Tint,Tint-9,Tint-19),R,.28);
        const FVector End=Start+Drift;
        FHitResult Landing;
        const bool Contact=Owner->GetWorld()->LineTraceSingleByChannel(Landing,
            FVector(End.X,End.Y,FMath::Max(Floor+65.,Start.Z)),FVector(End.X,End.Y,Floor-1800.),
            ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(FragmentFloor),true));
        const double RestZ=Contact?Landing.ImpactPoint.Z:Floor;
        const double Drop=FMath::Max(0.,Start.Z-RestZ-Half.Z);
        auto* Mesh=Debris(Group,false);
        const double Lift=R.FRandRange(30.f,119.f);
        const float Duration=float((FMath::Sqrt(2.*Lift)+FMath::Sqrt(2.*(Lift+Drop)))/FMath::Sqrt(980.));
        Motion.Add({Mesh,Start,Drift,R.VRand(),2.*PI*R.RandRange(1,3),Drop,Lift,Now,Duration,false,false,false});
    }
}

void FCombatDestructionState::Collapse(int32 Id,const FCombatBlast& B,FRandomStream& R,
    const TArray<FCombatFighter>& People,FCombatGeometryChange& Change)
{
    auto& House=Houses[Id];
    if(House.Down)return;
    House.Down=true;
    const auto T=House.Pose;
    const auto Box=House.Local.TransformBy(T);
    const auto Base=T.GetLocation();
    Change.Collapsed.Add(Box);
    Change.Bounds+=Box;
    // An asymmetric failure front travels out from the damaged bay. Divide the
    // actual damaged storeys into independent falling sections, not scaled copies.
    for(int PartId:House.Members)
    {
        auto& P=Parts[PartId];
        Modified.Add(PartId);
        P.Show(false);P.Gone=true;
        const double Alt=FMath::Max(0.,P.Box.Min.Z-Base.Z);
        const bool Draw=FApp::CanEverRender() && !IsRunningCommandlet();
        // Consume the same random sequence with rendering disabled.
        const int Columns=FMath::Clamp(FMath::RoundToInt(House.Local.GetSize().X/340.),2,12);
        const int Rows=House.Local.GetSize().Y>810.?2:1;
        const int Num=Columns*Rows;
        const FVector Axis=T.TransformVectorNoScale(FVector(1.,R.FRandRange(-.17,.17),.055));
        const FVector Across=T.TransformVectorNoScale(FVector(R.FRandRange(-.12,.12),1.,-.048));
        const double Step=House.Local.GetSize().X/Columns;
        const double Zero=Base.Dot(Axis)+House.Local.Min.X;
        TArray<FSections> Bins;
        Bins.SetNum(Num);
        if(Draw)
        {
            const auto Original=Geometry(P);
            FSections Facades;
            FRandomStream Local(uint32(GetTypeHash(P.Box.Min))^uint32(R.GetCurrentSeed()));
            TMap<int32,TArray<FWallChip>> Fragments;
            for(const auto& Pair:Original)
            {
                const auto& V=Pair.Value.ProcVertexBuffer;
                const auto& Ind=Pair.Value.ProcIndexBuffer;
                const bool Finish=Pair.Key<0 || (Pair.Key<64 && (P.Profile.WallMaterials & (uint64(1)<<Pair.Key))!=0);
                for(int J=0;J<Ind.Num();J+=3)
                {
                    const auto& A=V[Ind[J]];const auto& E=V[Ind[J+1]];const auto& C=V[Ind[J+2]];
                    if(Finish && FMath::Abs(A.Normal.Z)<.08 && FMath::Max3(A.Position.Z,E.Position.Z,C.Position.Z)>Base.Z+43.)
                    {
                        const FVector Pos=T.InverseTransformPosition((A.Position+E.Position+C.Position)/3.);
                        const FVector N=T.InverseTransformVectorNoScale(A.Normal);
                        const auto Size=House.Local.GetExtent();
                        const bool FacingX=FMath::Abs(N.X)>.985 && FMath::Abs(Pos.X)>Size.X-95.;
                        const bool FacingY=FMath::Abs(N.Y)>.985 && FMath::Abs(Pos.Y)>Size.Y-215.;
                        if((FacingX || FacingY) && Pos.Dot(N)>0.)
                        {
                            BatchWall(A,E,C,Facades.FindOrAdd(Pair.Key),Fragments.FindOrAdd(Pair.Key),B.Origin,Base,B.Born,Local);
                            continue;
                        }
                    }
                    const double Min=FMath::Min3(A.Position.Dot(Axis),E.Position.Dot(Axis),C.Position.Dot(Axis));
                    const double Max=FMath::Max3(A.Position.Dot(Axis),E.Position.Dot(Axis),C.Position.Dot(Axis));
                    const int Begin=FMath::Clamp(FMath::FloorToInt((Min-Zero)/Step),0,Columns-1);
                    const int End=FMath::Clamp(FMath::FloorToInt((Max-Zero)/Step),0,Columns-1);
                    FBreachPolygon Tail={A,E,C};
                    for(int Column=Begin;Column<=End;++Column)
                    {
                        FBreachPolygon Part,Next;
                        if(Column==End)Part=MoveTemp(Tail);
                        else Split(Tail,Axis,Zero+Step*(Column+1),Part,Next);
                        Tail=MoveTemp(Next);
                        FBreachPolygon Row[2];
                        if(Rows==2)Split(Part,Across,Base.Dot(Across),Row[0],Row[1]);
                        else Row[0]=MoveTemp(Part);
                        for(int L=0;L<Rows;++L)
                            for(int N=2;N<Row[L].Num();++N)
                                Triangle(Bins[L*Columns+Column].FindOrAdd(Pair.Key),Row[L][0],Row[L][N-1],Row[L][N]);
                    }
                }
            }
            auto* Wall=Publish(Owner,Facades,[&](int Slot){return Surface(P,Slot);},false,TEXT("Combat.WallChips"));
            if(Wall)
            {
                Remains.Add(Wall);
                int Section=0,Count=0;
                for(auto& Pair:Facades)
                {
                    auto& Chips=Fragments.FindChecked(Pair.Key);
                    Count+=Chips.Num();
                    auto& Batch=Crumbling.AddDefaulted_GetRef();
                    Batch.Mesh=Wall;Batch.Section=Section++;Batch.Last=B.Born;
                    Batch.Chips=MoveTemp(Chips);
                }
                if(Trace)UE_LOG(LogCombat,Display,TEXT("fracture wall batch %s shards=%d"),*P.Source->GetStaticMesh()->GetName(),Count);
            }
        }
        if(P.Patch.IsValid())P.Patch->DestroyComponent();
        for(int K=0;K<Num;++K)
        {
            const FVector Pivot=T.TransformPosition(FVector(House.Local.Min.X+Step*(K%Columns+.5),
                House.Local.Min.Y+House.Local.GetSize().Y*(K/Columns+.5)/Rows,Alt));
            const double Gap=FVector::Dist2D(Pivot,B.Origin);
            const float Start=B.Born+float(.00014*Gap+Alt*.00018)+R.FRandRange(0.f,.14f);
            const FVector Drift=(Base-Pivot).GetSafeNormal2D()*R.FRandRange(25.f,123.f)+R.VRand()*47.;
            const FVector SpinAxis=R.VRand().GetSafeNormal2D();
            const double Angle=R.FRandRange(.14f,.58f);
            const double Drop=P.Box.Max.Z-Base.Z+390.;
            const float Duration=float(FMath::Sqrt(2.*Drop/1150.));
            if(!Draw)continue;
            auto* Mesh=Publish(P.Source->GetOwner(),Bins[K],[&](int Slot){return Surface(P,Slot);},
                false,TEXT("Combat.Falling"),false,Pivot);
            if(Mesh)
            {
                Remains.Add(Mesh);
                Motion.Add({Mesh,Pivot,Drift,SpinAxis,Angle,Drop,0.,Start,Duration,false,true,true});
            }
        }
    }

    // Reserve a cross through the foundation and a direct corridor from every
    // occupant (including casualties) to an exterior face. Never push a body,
    // issue wounds or use a rigid body impulse against the character.
    const FVector Ext=House.Local.GetExtent();
    const double X=FMath::Max(165.,Ext.X-82.),Y=FMath::Max(165.,Ext.Y-100.);
    TArray<TPair<FVector,FVector>> Lanes;
    Lanes.Emplace(FVector(-X-240.,0,0),FVector(X+240.,0,0));
    Lanes.Emplace(FVector(0,-Y-240.,0),FVector(0,Y+240.,0));
    for(const auto& F:People)
    {
        FVector P=T.InverseTransformPosition(F.Foot);
        if(FMath::Abs(P.X)>X+310. || FMath::Abs(P.Y)>Y+310.)continue;
        P.Z=0.;
        Lanes.Emplace(P,FVector(P.X,P.Y>=0?Y+260.:-Y-260.,0));
        Lanes.Emplace(P,FVector(P.X,0,0));
    }
    for(const auto& L:Lanes)
    {
        const int Steps=FMath::Max(1,FMath::CeilToInt(FVector::Dist(L.Key,L.Value)/255.));
        for(int I=0;I<=Steps;++I)Change.Access.Add(T.TransformPosition(FMath::Lerp(L.Key,L.Value,double(I)/Steps)));
    }

    // Leave discontinuous, individually destructible wall stubs. A waist-high
    // crest is useful for a crouched soldier while still permitting a peek.
    int Survivors=0;
    for(int Side=0;Side<4;++Side)
    {
        const bool AlongX=Side<2;
        const double Wide=AlongX?X:Y;
        const double Depth=AlongX?Y:X;
        const double Sign=(Side%2)?1.:-1.;
        const int Count=FMath::Max(2,FMath::FloorToInt(Wide*2./294.));
        for(int I=0;I<Count;++I)
        {
            const double U=Wide*((I+.5)*2./Count-1.)+R.FRandRange(-26.f,26.f);
            const double V=Sign*(Depth-R.FRandRange(10.f,65.f));
            const FVector Local=AlongX?FVector(U,V,0):FVector(V,U,0);
            const double W=R.FRandRange(74.f,135.f);
            if(Lanes.ContainsByPredicate([&](const auto& L)
                {return FMath::PointDistToSegment(Local,L.Key,L.Value)<W+95.;}))continue;
            const FVector World=T.TransformPosition(Local);
            if(FVector::Dist2D(World,B.Origin)<179. || (Survivors>1 && R.FRand()<.33f))continue;
            const FQuat Q=T.GetRotation()*FRotator(0,(AlongX?0.:90.)+R.FRandRange(-9.f,9.f),0).Quaternion();
            const double H=Survivors==0?131.:R.FRandRange(77.f,146.f);
            FSections Stump;
            // Fractured silhouette: offset courses with one torn end, mortar
            // core and exposed brick on both faces, plus a sloping apron.
            const int Columns=FMath::Max(4,FMath::RoundToInt(2.*W/FWallSite::Width));
            const int High=R.RandRange(1,Columns-2);
            const int Lean=R.RandRange(0,1)?1:-1;
            const int BaseTone=R.RandRange(105,164);
            Block(Stump.FindOrAdd(Stone),World+FVector(0,0,H*.4-6.),FVector(W*.92,14,H*.4+10.),Q,
                FColor(BaseTone,BaseTone-7,BaseTone-16),R,.14);
            for(int Col=0;Col<Columns;++Col)
            {
                const double Offset=W*((Col+.5)*2./Columns-1.);
                const double Crest=H+R.FRandRange(-10.f,14.f)-FMath::Abs(Col-High)*4.+Lean*(Col-Columns*.5)*1.6;
                const double Top=FMath::Max(H*.68,Crest);
                const int Courses=FMath::CeilToInt(Top/FWallSite::Height);
                for(int Row=0;Row<Courses;++Row)
                {
                    const FVector C=World+Q.RotateVector(FVector(Offset+((Row%2)-.5)*9.,R.FRandRange(-4,4),4.+Row*FWallSite::Height));
                    const int Shade=R.RandRange(106,202);
                    const FQuat Tilt=Q*FRotator(R.FRandRange(-6,6),R.FRandRange(-6,6),R.FRandRange(-5,5)).Quaternion();
                    Block(Stump.FindOrAdd(Brick),C,FVector(W/Columns+.65,17.,4.7),Tilt,FColor(Shade,Shade-10,Shade-21),R,.18);
                }
            }
            for(int J=0;J<42;++J)
            {
                const double X0=R.FRandRange(-W,W),Y0=R.FRandRange(-82.f,82.f);
                const double Z=R.FRandRange(4.f,22.f)+(1.-FMath::Abs(Y0)/82.)*R.FRandRange(2,55);
                const FVector C=World+Q.RotateVector(FVector(X0,Y0,Z));
                Block(Stump.FindOrAdd(J%3?Stone:Plaster),C,FVector(R.FRandRange(5,13),9,6),
                    FRotator(R.FRandRange(-44,44),R.FRandRange(0,180),R.FRandRange(-42,42)).Quaternion(),FColor(163,151,142),R,.36);
            }
            auto* Mesh=Debris(Stump,true);
            Ruins.Add({Mesh,Mesh->Bounds.GetBox(),0});
            ++Survivors;
        }
    }
    // On a small shed the two reserved lanes may occupy the entire
    // perimeter band. Keep a collapsed timber corner outside those lanes.
    if(!Survivors)
    {
        for(int K=0;K<4;++K)
        {
            const FVector Corner((K&1?1.:-1.)*(Ext.X-52.),(K&2?1.:-1.)*(Ext.Y-48.),0);
            if(Lanes.ContainsByPredicate([&](const auto& L)
                {return FMath::PointDistToSegment(Corner,L.Key,L.Value)<137.;}))continue;
            const FVector P=T.TransformPosition(Corner);
            if(FVector::Dist2D(P,B.Origin)<148.)continue;
            FSections Stack;
            const FQuat Q=T.GetRotation();
            Block(Stack.FindOrAdd(Stone),P+FVector(0,0,38),FVector(72,49,46),Q,FColor(143,136,129),R);
            for(int J=0;J<7;++J)
            {
                const FQuat Twist=Q*FRotator(R.FRandRange(-4,5),R.FRandRange(-9,9),0).Quaternion();
                Block(Stack.FindOrAdd(Wood),P+FVector(0,0,70.+J*9.),FVector(R.FRandRange(62,89),39,7),
                      Twist,FColor(163,141,122),R,.08);
            }
            auto* Mesh=Debris(Stack,true);
            Ruins.Add({Mesh,Mesh->Bounds.GetBox(),0});
            ++Survivors;
            break;
        }
    }
    // A shallow non-blocking bed of shattered masonry, roofing and joists
    // bridges the gaps between the standing fragments without sealing exits.
    FSections Litter;
    // Tilted slabs, broken roof panels and loose timbers mark the former
    // interior partitions. Keep tall heaps away from all exit lanes.
    for(int I=0;I<int(X*Y/17500.);++I)
    {
        FVector P(R.FRandRange(-X,X),R.FRandRange(-Y,Y),0.);
        if(Lanes.ContainsByPredicate([&](const auto& L){return FMath::PointDistToSegment(P,L.Key,L.Value)<196.;}))continue;
        const double Width=R.FRandRange(66,132);
        const FQuat Rot=T.GetRotation()*FRotator(0,R.FRandRange(-50,50),0).Quaternion();
        for(int J=0;J<17;++J)
        {
            const FVector Delta=Rot.RotateVector(FVector(R.FRandRange(-Width,Width),R.FRandRange(-63,63),R.FRandRange(4,23)));
            Block(Litter.FindOrAdd(J%2?Stone:Brick),T.TransformPosition(P)+Delta,FVector(38,22,17),
                FRotator(R.FRandRange(-28,28),R.FRandRange(-180,180),R.FRandRange(-28,28)).Quaternion(),
                FColor(136,122,112),R,.4);
        }
        const FQuat Slant=Rot*FRotator(R.FRandRange(-16,16),0,R.FRandRange(-15,15)).Quaternion();
        Block(Litter.FindOrAdd(I%3?Plaster:Roof),T.TransformPosition(P)+FVector(0,0,38),FVector(Width,68,10),
            Slant,FColor(146,138,127),R,.3);
    }
    const int Amount=FMath::Clamp(int(X*Y/935.),160,1400);
    for(int I=0;I<Amount;++I)
    {
        const int Mat=I%17==0?Wood:(I%7==0?Roof:(I%3?Stone:Brick));
        const double Size=R.FRandRange(5,Mat==Brick?9:22);
        FVector L(R.FRandRange(-X,X),R.FRandRange(-Y,Y),R.FRandRange(0,6));
        const double Edge=FMath::Max(FMath::Abs(L.X/X),FMath::Abs(L.Y/Y));
        if(Edge>.76)L.Z+=R.FRandRange(1,14);
        const FVector Half(Mat==Wood?Size*4.2:Size*1.5,Mat==Wood?6.:Size,Mat==Wood?4.:Size*.37);
        const double Pitch=Mat==Wood?4.:25.;
        const FQuat Q=FRotator(R.FRandRange(-Pitch,Pitch),R.FRandRange(0,360),R.FRandRange(-24,24)).Quaternion();
        const int Shade=R.RandRange(84,192);
        Block(Litter.FindOrAdd(Mat),T.TransformPosition(L),Half,Q,FColor(Shade,Shade-11,Shade-22),R,.27);
    }
    Debris(Litter,false);
    if(Trace)UE_LOG(LogCombat,Display,TEXT("fracture collapse %.2f %.2f floors=%d supports=%.2f cover=%d"),
        Base.X*.01,Base.Y*.01,House.Members.Num(),House.Support,Survivors);
}

FCombatGeometryChange UCombatDestructionComponent::Strike(const FCombatBlast& B,int32 Seed,const TArray<FCombatFighter>& People)
{
    FCombatGeometryChange Change;
#if WITH_EDITOR
    LastBrickCount=0;LargestBrickCm=0.;
#endif
    if(!State || B.Kind==ECombatPayload::Smoke)return Change;
    auto& S=*State;
    const bool Rocket=B.Kind==ECombatPayload::RPG;
    const double Reach=Rocket?568.:335.;
    const auto Lo=S.Cell(B.Origin-FVector(Reach)),Hi=S.Cell(B.Origin+FVector(Reach));
    TArray<int32> Hits=S.LargeMeshes;
    for(int X=Lo.X;X<=Hi.X;++X)for(int Y=Lo.Y;Y<=Hi.Y;++Y)
        if(auto* List=S.Grid.Find(FIntPoint(X,Y)))for(int Id:*List)Hits.AddUnique(Id);
    // Geometric ordering keeps support loss and the collapse sequence stable
    // across map loads, independent of actor registration or camera culling.
    Hits.Sort([&](int A,int D)
    {
        const auto& P=S.Parts[A];const auto& Q=S.Parts[D];
        if(P.Box.Min.X!=Q.Box.Min.X)return P.Box.Min.X<Q.Box.Min.X;
        if(P.Box.Min.Y!=Q.Box.Min.Y)return P.Box.Min.Y<Q.Box.Min.Y;
        return P.Box.Min.Z<Q.Box.Min.Z;
    });
    const auto Key=FIntVector(B.Origin);
    FRandomStream R(int32(HashCombineFast(GetTypeHash(Key),uint32(Seed))));
    TArray<int32> Unstable;
    for(auto& Ruin:S.Ruins)
    {
        if(!Ruin.Mesh.IsValid())continue;
        const double Dist=FMath::Sqrt(Ruin.Box.ComputeSquaredDistanceToPoint(B.Origin));
        if(Dist>Reach)continue;
        Ruin.Damage+=(Rocket?1.26:.04)*(1.-Dist/Reach);
        if(Ruin.Damage<1.f)continue;
        Change.Bounds+=Ruin.Box;
        Ruin.Mesh->DestroyComponent();
        S.Scatter(Ruin.Box.GetCenter(),B.Origin,Ruin.Box.Min.Z+6.,Stone,true,B.Born,R);
    }
    // Claim at most one directly hit face for this explosion. Choose it
    // against the pre-edit mesh, so a second section on the far side of a
    // corner cannot receive a free strike from the same rocket.
    int WallId=INDEX_NONE;
    double WallGap=39.;
    FVector Contact=B.Origin,SurfaceNormal=B.Normal;
    FSections ContactMesh;
    if(Rocket)for(int Id:Hits)
    {
        const auto& P=S.Parts[Id];
        const auto Type=P.Profile.Type;
        if(Type!=EKind::Building && Type!=EKind::Masonry && Type!=EKind::Panel)continue;
        if(P.Gone || !P.Source.IsValid() || P.Box.ComputeSquaredDistanceToPoint(B.Origin)>WallGap*WallGap)continue;
        auto Mesh=S.Geometry(P);
        const double Floor=Type==EKind::Building?P.Pose.GetLocation().Z+48.:-UE_BIG_NUMBER;
        if(!Closest(Mesh,B.Origin,Contact,WallGap,Floor,SurfaceNormal))continue;
        ContactMesh=MoveTemp(Mesh);
        WallId=Id;
    }
    for(int Id:Hits)
    {
        auto& P=S.Parts[Id];
        if(P.Gone || !P.Source.IsValid() || P.Box.ComputeSquaredDistanceToPoint(B.Origin)>Reach*Reach)continue;
        const auto Type=P.Profile.Type;
        const FVector Base=P.Pose.GetLocation();
        const bool Building=Type==EKind::Building;
        const bool Cuttable=Building || Type==EKind::Panel || Type==EKind::Cable || Type==EKind::Masonry;
        FVector Hit=P.Box.GetClosestPointTo(B.Origin);
        double D=FVector::Dist(Hit,B.Origin);
        FVector Normal=B.Normal;
        FSections Model;
        const double Floor=Building?Base.Z+48.:-UE_BIG_NUMBER;
        if(Cuttable)
        {
            if(Type==EKind::Cable)
            {
                Model=S.Geometry(P);
                D=Reach;
                if(!Closest(Model,B.Origin,Hit,D,Floor,Normal))continue;
            }
            else
            {
                if(Id!=WallId)continue;
                Hit=Contact;Normal=SurfaceNormal;D=WallGap;
                Model=MoveTemp(ContactMesh);
            }
        }
        if(Type==EKind::Tree)
        {
            Hit=FMath::ClosestPointOnSegment(B.Origin,Base,Base+P.Pose.GetRotation().GetAxisZ()*S.Upright[P.Trunk].GetScale3D().Z*100.);
            D=FMath::Max(0.,FVector::Dist(Hit,B.Origin)-P.Profile.Size*P.Pose.GetScale3D().X);
        }
        if(D>=Reach)continue;
        if(D>64.)
        {
            FHitResult Stop;
            const FVector Start=B.Origin+B.Normal*10.+FVector(0,0,8);
            if(GetWorld()->LineTraceSingleByChannel(Stop,Start,Hit,ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(StructuralShield),true))
                && Stop.GetComponent()!=P.Source.Get() && Stop.GetComponent()!=P.Patch.Get() &&
                Stop.GetComponent()!=S.Trunks.Get() && FVector::Dist(Stop.ImpactPoint,Hit)>32.)continue;
        }
        const double Force=1.-D/Reach;
        if(Cuttable)
        {
            if(Type==EKind::Masonry || Building || Type==EKind::Panel)
            {
                // Splash does not spend a hit on the next panel, floor or
                // room behind the contact. Wall strikes and actual re-hits
                // are evaluated against the previously clipped mesh.
                FWallSite* Site=nullptr;
                double Best=51.*51.;
                for(auto& Existing:P.Walls)
                {
                    const auto Offset=B.Origin-Existing.Origin;
                    const double Along=Offset.Dot(Existing.Normal);
                    const double Across=(Offset-Existing.Normal*Along).SizeSquared();
                    if(FMath::Abs(Along)>35. || Across>Best)continue;
                    // A hit on a recessed return still counts toward the
                    // patch, but a fresh orthogonal face has its own health.
                    if(FMath::Abs(Normal.Dot(Existing.Normal))<.7 && Across>16.*16.)continue;
                    Site=&Existing;Best=Across;
                }
                if(!Site)
                {
                    if(Normal.IsNearlyZero())continue;
                    Site=&P.Walls.Emplace_GetRef(Hit,Normal);
                }
                if(Site->Stage>=3)
                {
                    if(Best<23.*23.)continue;
                    // Subsequent shots at the rim start on fresh material.
                    Site=&P.Walls.Emplace_GetRef(Hit,Normal);
                }
                ++Site->Stage;
                int Removed=0;
                auto Bricks=ExtractBricks(Model,*Site,R,Floor,Removed);
                if(Bricks.IsEmpty())
                {
                    --Site->Stage;
                    if(!Site->Stage)P.Walls.RemoveAtSwap(int(Site-P.Walls.GetData()));
                    continue;
                }
                const bool Open=Site->Stage>=3;
                const auto Impact=Site->Origin;
                double Largest=0.;
#if WITH_EDITOR
                LastBrickCount=Bricks.Num();
#endif
                for(auto& Piece:Bricks)
                {
                    Largest=FMath::Max(Largest,Bounds(Piece.Faces).GetSize().Length());
                    S.LaunchBrick(P,Piece,R,Open);
                }
                S.Replace(Id,Model);
                Change.Bounds+=FBox(Impact-FVector(85.),Impact+FVector(85.));
                if(Open)Change.Access.Add(Impact);
                if(Building)
                {
                    auto& H=S.Houses[P.Building];
                    if(Open)Change.Openings.Add({H.Pose.GetLocation(),Impact,Site->Normal,Removed});
                    const double Span=H.Local.GetSize().X+H.Local.GetSize().Y;
                    const double Capacity=FMath::Max(2.35,Span/840.)*P.Profile.Size;
                    const double Height=Impact.Z-Base.Z;
                    const double Level=Height<325.?1.:(Height<640.?.56:.28);
                    const double Load=FMath::Abs(Site->Normal.Z)<.65?1.:.21;
                    const double Loss=Site->Stage==1?.065:Site->Stage==2?.145:.79;
                    H.Support+=Loss*Level*Load/Capacity;
                    if(H.Support>=1.)Unstable.AddUnique(P.Building);
                }
#if WITH_EDITOR
                LargestBrickCm=Largest;
#endif
                if(S.Trace)UE_LOG(LogCombat,Display,TEXT("masonry %s step=%d cells=%d pieces=%d max_cm=%.2f x=%.1f y=%.1f z=%.1f support=%.3f"),
                    *P.Source->GetStaticMesh()->GetName(),Site->Stage,Removed,Bricks.Num(),Largest,
                    Impact.X,Impact.Y,Impact.Z,Building?S.Houses[P.Building].Support:0.);
                continue;
            }
            const double Radius=185.*FMath::Max(.38,1.-D/345.)*R.FRandRange(.90f,1.13f);
            const FCut Cut(Hit,Radius,R);
            FSections Detached;
            Carve(Model,Cut,Floor,&Detached);
            if(!Detached.IsEmpty())S.LaunchDetached(Detached,Hit,B.Origin,B.Born,R,65.f,true);
            S.Replace(Id,Model);
            Change.Bounds+=FBox(Hit-FVector(Radius*1.55),Hit+FVector(Radius*1.55));
            continue;
        }
        double Power=0.;
        switch(Type)
        {
            case EKind::Tree: Power=Rocket?1.66:.03;break;
            case EKind::Timber: Power=Rocket?3.45:2.85;break;
            case EKind::Light: Power=Rocket?2.78:1.95;break;
            case EKind::Pole:
            case EKind::Vehicle:
            case EKind::Metal: Power=Rocket?1.75:.38;break;
            case EKind::Fixture: Power=Rocket?2.78:1.95;break;
            case EKind::Stone: Power=Rocket?.74:.018;break;
            default:break;
        }
        S.Modified.Add(Id);
        P.Damage+=Power*Force;
        if(P.Damage<1.f)continue;
        if(Type==EKind::Tree)
        {
            S.Fell(Id,B,R,Change);
            S.Scatter(Base+FVector(0,0,68),B.Origin,Base.Z+9.,Wood,false,B.Born,R);
            continue;
        }
        if(Type==EKind::Vehicle && !P.Patch.IsValid())
        {
            // A burnt-out lower body remains an obstacle until hit again.
            auto Wreck=S.Geometry(P);
            if(!Wreck.IsEmpty())
            {
                const FCut Tear(Hit,78.,R);
                Carve(Wreck,Tear,-UE_BIG_NUMBER);
                for(auto& Pair:Wreck)
                {
                    auto& Section=Pair.Value;
                    Section.SectionLocalBox.Init();
                    for(auto& Vertex:Section.ProcVertexBuffer)
                    {
                        auto& V=Vertex.Position;
                        const double Height=FMath::Max(0.,V.Z-Base.Z-74.);
                        const double Bend=FMath::Clamp(1.-FVector::Dist2D(V,Hit)/510.,.2,1.);
                        V.Z-=Height*(.22+.54*Bend);
                        Vertex.Color=FColor(49,43,39);
                        Section.SectionLocalBox+=V;
                    }
                }
                S.Replace(Id,Wreck);
                P.Damage=0.f;Change.Bounds+=P.Box;
                S.Scatter(Hit,B.Origin,Base.Z,Iron,true,B.Born,R);
                if(S.Trace)UE_LOG(LogCombat,Display,TEXT("fracture wreck %s"),*P.Source->GetStaticMesh()->GetName());
                continue;
            }
        }
        if(Type==EKind::Pole)
        {
            // Lights have a shared pivot with their pole. Wires, however, are
            // one mesh per road: lower just the two spans losing this support.
            for(int Other:Hits)
            {
                auto& Item=S.Parts[Other];
                if(Item.Gone || !Item.Source.IsValid())continue;
                if(Item.Profile.Type==EKind::Fixture && Item.Pose.GetLocation().Equals(Base,2.))
                {
                    S.Modified.Add(Other);Item.Show(false);Item.Gone=true;
                }
                if(Item.Profile.Type!=EKind::Cable || !Item.Box.ExpandBy(160.).IsInsideOrOnXY(Base))continue;
                auto Wires=S.Geometry(Item);
                bool Touched=false;
                for(auto& Pair:Wires)
                {
                    auto& Section=Pair.Value;
                    Section.SectionLocalBox.Init();
                    for(auto& Vertex:Section.ProcVertexBuffer)
                    {
                        auto& V=Vertex.Position;
                        const double D0=FVector::Dist2D(Base,V);
                        if(D0<1880.)
                        {
                            V.Z=FMath::Lerp(Base.Z+5.,V.Z,FMath::SmoothStep(120.,1880.,D0));
                            Touched=true;
                        }
                        Section.SectionLocalBox+=V;
                    }
                }
                if(Touched)S.Replace(Other,Wires);
            }
        }
        // Break the authored mesh into a detached section. The remaining
        // source geometry stays in the world and can be hit again.
        FSections Remnant=S.Geometry(P), Detached;
        const float CutRadius=FMath::Clamp(66.f+Force*96.f,58.f,176.f);
        const FCut Cut(Hit,CutRadius,R);
        Carve(Remnant,Cut,-UE_BIG_NUMBER,&Detached);
        if(!Detached.IsEmpty())
        {
            S.Replace(Id,Remnant);
            S.LaunchDetached(Detached,Hit,B.Origin,B.Born,R,82.f,true);
            P.Damage=0.f;
            Change.Bounds+=P.Box;
            if(S.Trace)UE_LOG(LogCombat,Display,TEXT("fracture fragment %s instance=%d"),
                *P.Source->GetStaticMesh()->GetName(),P.Index);
        }
        else
        {
            P.Gone=true;P.Show(false);
            Change.Bounds+=P.Box;
        }
    }
    for(int Id:Unstable)S.Collapse(Id,B,R,People,Change);
    if(!Change.Openings.IsEmpty() || !Change.Collapsed.IsEmpty())OnStructureChanged.Broadcast(Change);
    return Change;
}

void UCombatDestructionComponent::Animate(float Now)
{
    if(!State)return;
    auto& S=*State;
    for(int I=S.Crumbling.Num()-1;I>=0;--I)
        if(S.Crumbling[I].Update(Now,GetWorld()->GetGravityZ()))S.Crumbling.RemoveAtSwap(I);
    for(int I=S.Falls.Num()-1;I>=0;--I)
    {
        const auto& F=S.Falls[I];
        auto& P=S.Parts[F.Part];
        auto* Layer=Cast<UInstancedStaticMeshComponent>(P.Source.Get());
        const double U=FMath::Clamp(double((Now-F.Start)/F.Duration),0.,1.);
        const double T=FMath::Min(1.,U/.855);
        const double Bounce=U>.855?.043*FMath::Sin((U-.855)*PI/.145):0.;
        const double Turn=T*(.14+.86*T)-Bounce;
        const FQuat Q=FQuat::Slerp(FQuat::Identity,F.Turn,Turn)*P.Pose.GetRotation();
        if(Layer)Layer->UpdateInstanceTransform(P.Index,FTransform(Q,FMath::Lerp(P.Pose.GetLocation(),F.Rest,Turn),
            P.Pose.GetScale3D()),true,true,true);
        if(U>=1.)S.Falls.RemoveAtSwap(I);
    }
    for(int I=S.Motion.Num()-1;I>=0;--I)
    {
        const auto& M=S.Motion[I];
        auto* Mesh=M.Mesh.Get();
        if(!Mesh){S.Motion.RemoveAtSwap(I);continue;}
        if(Now<M.Start)continue;
        const double U=FMath::Clamp(double((Now-M.Start)/M.Duration),0.,1.);
        const double T=M.Discard?U*U:U;
        const FQuat Q(M.Axis,T*M.Angle);
        const double Kick=2.*FMath::Sqrt(M.Lift)*(FMath::Sqrt(M.Lift)+FMath::Sqrt(M.Lift+M.Drop));
        const double Z=Kick*U*(1.-U)-M.Drop*U*U;
        const FVector Location=M.LocalPivot ? M.Pivot+M.Drift*T+FVector(0,0,Z)
            : M.Pivot-Q.RotateVector(M.Pivot)+M.Drift*T+FVector(0,0,Z);
        Mesh->SetWorldLocationAndRotation(Location,Q,false,nullptr,ETeleportType::TeleportPhysics);
        if(U>=1.)
        {
            if(M.Discard)Mesh->DestroyComponent();
            else if(M.Solid)
            {
                Mesh->SetCollisionProfileName(TEXT("BlockAll"));
                Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
                Mesh->ComponentTags.Add(TEXT("Combat.Rubble"));
            }
            S.Motion.RemoveAtSwap(I);
        }
    }
}

bool UCombatDestructionComponent::Restore()
{
    if(!State || State->Modified.IsEmpty())return false;
    auto& S=*State;
    for(auto& M:S.Motion)if(M.Discard && M.Mesh.IsValid())M.Mesh->DestroyComponent();
    for(auto& M:S.Remains)if(M.IsValid())M->DestroyComponent();
    for(int Id:S.Modified)
    {
        auto& P=S.Parts[Id];
        if(P.Patch.IsValid())P.Patch->DestroyComponent();
        if(P.Gone || !P.PatchSlots.IsEmpty())P.Show(true);
        if(P.Trunk>=0 && P.Gone && S.Trunks.IsValid())
            S.Trunks->UpdateInstanceTransform(P.Trunk,S.Upright[P.Trunk],true,true,true);
        P.Damage=0;P.Gone=false;P.PatchSlots.Reset();P.Patch.Reset();P.Walls.Reset();
    }
    for(auto& H:S.Houses){H.Down=false;H.Support=0.;}
    for(auto& Log:S.Logs)if(Log.IsValid())Log->DestroyComponent();
    S.Logs.Reset();
    S.Crumbling.Reset();S.Motion.Reset();S.Remains.Reset();S.Ruins.Reset();S.Falls.Reset();S.Modified.Reset();S.Felled.Reset();
    OnStructuresRestored.Broadcast();
    return true;
}

void FCombatDestructionState::LaunchBrick(FPart& Source,FBrickPiece& Piece,FRandomStream& R,bool Breach)
{
    const auto Box=Bounds(Piece.Faces);
    const auto Pivot=Box.GetCenter();
    const auto N=Piece.Outward;
    const auto Out=N*R.FRandRange(118.,Breach?330.:205.)+R.VRand()*R.FRandRange(35.,124.)+
        FVector(0,0,R.FRandRange(39.,Breach?174.:108.));
    const auto Spin=R.VRand()*R.FRandRange(2.6,11.);
    // No visual physics are needed for an accelerated match without a renderer.
    // These small fragments never participate in tactical traces.
    if(!FApp::CanEverRender() || IsRunningCommandlet())return;
    const FVector E=Box.GetExtent().ComponentMax(FVector(1.35))*.86;
    TArray<FVector> Hull;
    for(int I=0;I<8;++I)Hull.Add(E*FVector(I&1?1.:-1.,I&2?1.:-1.,I&4?1.:-1.));
    auto* Mesh=Publish(Owner,Piece.Faces,[&](int Slot){return Surface(Source,Slot);},
        false,TEXT("Combat.Brick"),false,Pivot,&Hull);
    if(!Mesh)return;
    Remains.Add(Mesh);
    Mesh->SetWorldLocation(Pivot+N*(Piece.Depth+.9),false,nullptr,ETeleportType::TeleportPhysics);
    Mesh->SetLinearDamping(.11f);
    Mesh->SetAngularDamping(.91f);
    Mesh->SetSimulatePhysics(true);
    Mesh->SetPhysicsLinearVelocity(Out);
    Mesh->SetPhysicsAngularVelocityInRadians(Spin);
}

void FCombatDestructionState::LaunchDetached(const FSections& Pieces,FVector Pivot,FVector Origin,
    float Now,FRandomStream& R,float Lift,bool Solid)
{
    if(Pieces.IsEmpty())return;
    FSections Copy=Pieces;
    const FBox Box=Bounds(Copy);
    const FVector Start=Box.GetCenter();
    auto* Mesh=Publish(Owner,Copy,[&](int Slot)
        {return Finishes[Slot<0?Brick:FMath::Min(Slot,5)].Get();},false,
        TEXT("Combat.Fragment"),false,Pivot);
    if(!Mesh)return;
    const FVector Away=(Pivot-Origin).GetSafeNormal2D();
    const FVector Drift=(Away+R.VRand()*0.42).GetSafeNormal2D()*R.FRandRange(36.f,126.f);
    const FVector Axis=R.VRand().GetSafeNormal();
    const double Drop=FMath::Max(0.,Start.Z-(Box.Min.Z-Lift*.28));
    const float Duration=FMath::Clamp(float(FMath::Sqrt(2.*FMath::Max(30.,Lift+Drop)/980.)),.35f,1.8f);
    Remains.Add(Mesh);
    Motion.Add({Mesh,Pivot,Drift,Axis,R.FRandRange(.12f,.45f),Drop,Lift,Now,Duration,false,true,Solid});
}

void UCombatDestructionComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    Restore();
    if(State && State->Trunks.IsValid())State->Trunks->DestroyComponent();
    State.Reset();
    Super::EndPlay(Reason);
}
