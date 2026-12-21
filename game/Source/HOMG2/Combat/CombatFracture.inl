// Included once, inside CombatFracture. Positions are in world centimetres.
// Each cut subtracts a faceted volume from triangles, including long single
// quads across facades. Material seams, colours and both UV sets survive.
using FSection=FProcMeshSection;
using FVertex=FProcMeshVertex;
using FSections=TMap<int32,FSection>;
using FBreachPolygon=TArray<FVertex,TInlineAllocator<24>>;

struct FCut
{
    FVector Centre;
    double Radius;
    TArray<FVector> Planes;
    FCut(FVector P,double R,FRandomStream& Random,
        FVector Into=FVector::ZeroVector,double Depth=0.):Centre(P),Radius(R)
    {
        if(!Into.IsNearlyZero())
        {
            // A shallow volume removes front-face masonry while leaving its
            // back face. The axis points into the wall. On the last hit the
            // same cutting surface extends through the existing damage.
            const auto Basis=FRotationMatrix::MakeFromZ(Into);
            const FVector X=Basis.GetUnitAxis(EAxis::X),Y=Basis.GetUnitAxis(EAxis::Y);
            const double Phase=Random.FRandRange(0.f,.5f);
            for(int I=0;I<12;++I)
            {
                const double A=2.*PI*I/12.+Phase;
                const FVector Out=X*FMath::Cos(A)+Y*FMath::Sin(A);
                Planes.Add(Out/(R*Random.FRandRange(.78f,1.12f)));
            }
            Planes.Add(Into/FMath::Max(1.,Depth));
            Planes.Add(-Into/(R*.53));
            Radius=FMath::Max(R,Depth);
        }
        else
        {
            const double Phase=Random.FRandRange(0.f,.5f);
            for(int Ring=-1;Ring<=1;++Ring)
            {
                const int Sides=Ring==0?11:7;
                for(int I=0;I<Sides;++I)
                {
                    const double A=2.*PI*I/Sides+Phase+Ring*.41;
                    const FVector N=FVector(FMath::Cos(A),FMath::Sin(A),Ring*.95).GetSafeNormal();
                    Planes.Add(N/(Radius*Random.FRandRange(.78f,1.08f)));
                }
            }
            Planes.Add(FVector::UpVector/Radius);
            Planes.Add(-FVector::UpVector/Radius);
        }
    }
    double Signed(FVector V,FVector N) const {return (V-Centre).Dot(N)-1.;}
};

static FVertex Blend(const FVertex& A,const FVertex& B,double Alpha)
{
    FVertex R=A;
    R.Position=FMath::Lerp(A.Position,B.Position,Alpha);
    R.Normal=FMath::Lerp(A.Normal,B.Normal,Alpha).GetSafeNormal();
    R.Tangent.TangentX=FMath::Lerp(A.Tangent.TangentX,B.Tangent.TangentX,Alpha).GetSafeNormal();
    R.UV0=FMath::Lerp(A.UV0,B.UV0,Alpha);
    R.UV1=FMath::Lerp(A.UV1,B.UV1,Alpha);
    R.Color=FMath::Lerp(FLinearColor::FromSRGBColor(A.Color),FLinearColor::FromSRGBColor(B.Color),float(Alpha)).ToFColorSRGB();
    return R;
}

static void Triangle(FSection& S,const FVertex& A,const FVertex& B,const FVertex& C)
{
    if((B.Position-A.Position).Cross(C.Position-A.Position).SizeSquared()<.00001)return;
    const int32 Start=S.ProcVertexBuffer.Num();
    S.ProcVertexBuffer.Add(A);S.ProcVertexBuffer.Add(B);S.ProcVertexBuffer.Add(C);
    for(int I=0;I<3;++I)S.ProcIndexBuffer.Add(Start+I);
    S.SectionLocalBox+=A.Position;S.SectionLocalBox+=B.Position;S.SectionLocalBox+=C.Position;
}

// Split large slabs along shared oblique planes. Assigning a roof by
// triangle centre alone leaves long triangular sails across the wreck.
static void Split(const FBreachPolygon& Input,FVector Axis,double Offset,FBreachPolygon& Low,FBreachPolygon& High)
{
    if(Input.IsEmpty())return;
    FVertex Prev=Input.Last();
    double D0=Prev.Position.Dot(Axis)-Offset;
    for(const auto& V:Input)
    {
        const double D1=V.Position.Dot(Axis)-Offset;
        if((D0>0.)!=(D1>0.))
        {
            const FVertex Intersect=Blend(Prev,V,D0/(D0-D1));
            Low.Add(Intersect);High.Add(Intersect);
        }
        (D1>0.?High:Low).Add(V);
        Prev=V;D0=D1;
    }
}

static void Face(FSection& S,FVector A,FVector B,FVector C,FVector D,FColor Color,FVector Out)
{
    FVector Normal=(B-A).Cross(C-A).GetSafeNormal();
    if(Normal.IsNearlyZero())return;
    // UE static mesh front faces have clockwise winding.
    if(Normal.Dot(Out)>0.){Swap(B,D);Normal=-Normal;}
    const FVector X=(B-A).GetSafeNormal(),Y=(-Normal).Cross(X);
    FVertex V[4];
    int I=0;
    for(FVector P:{A,B,C,D})
    {
        auto& R=V[I++];
        R.Position=P;R.Normal=-Normal;R.Color=Color;
        R.UV0=FVector2D(P.Dot(X),P.Dot(Y))/135.;
        R.UV1=FVector2D(P.X,P.Y)/900.;
        R.Tangent=FProcMeshTangent(X,false);
    }
    Triangle(S,V[0],V[1],V[2]);Triangle(S,V[0],V[2],V[3]);
}

// Small faceted chunks retain a real source material and are used for
// detached bricks, boards and the final rubble layer.
static void Block(FSection& S,FVector P,FVector Half,FQuat Q,FColor Color,FRandomStream& R,double Rough=.15)
{
    FVector V[8];
    for(int I=0;I<8;++I)
    {
        FVector D(I&1?1.:-1.,I&2?1.:-1.,I&4?1.:-1.);
        for(int K=0;K<3;++K)D[K]*=1.-R.FRand()*Rough;
        V[I]=P+Q.RotateVector(Half*D);
    }
    for(int I=0;I<3;++I)
    {
        const int A=1<<I,B=1<<((I+1)%3),C=1<<((I+2)%3);
        for(int J:{0,A})
            Face(S,V[J],V[J+B],V[J+B+C],V[J+C],Color,V[J]-V[J^A]);
    }
}

static void Emit(FSection& Out,const FBreachPolygon& Poly)
{
    for(int J=2;J<Poly.Num();++J)Triangle(Out,Poly[0],Poly[J-1],Poly[J]);
}

static FBox Bounds(const FSections& Sections)
{
    FBox Box(ForceInit);
    for(const auto& Entry:Sections)Box+=Entry.Value.SectionLocalBox;
    return Box;
}

static void Subtract(FSection& S,const FCut& Cut,double PreserveZ,FSection& OutsideReveal,
    FSection& Detached,FSection& InsideReveal)
{
    const double ReachSq=FMath::Square(Cut.Radius*1.5);
    if(S.SectionLocalBox.ComputeSquaredDistanceToPoint(Cut.Centre)>ReachSq)return;
    FSection Out;
    // Preserve indexed, untouched triangles instead of expanding the entire
    // storey into independent vertices on every successive hit.
    Out.ProcVertexBuffer.Reserve(S.ProcVertexBuffer.Num());
    Out.ProcIndexBuffer.Reserve(S.ProcIndexBuffer.Num());
    TArray<int32> Remap;
    Remap.Init(INDEX_NONE,S.ProcVertexBuffer.Num());
    const auto& Ind=S.ProcIndexBuffer;
    const auto& V=S.ProcVertexBuffer;
    for(int I=0;I<Ind.Num();I+=3)
    {
        const auto& A=V[Ind[I]];const auto& B=V[Ind[I+1]];const auto& C=V[Ind[I+2]];
        const FBox Box=FBox(A.Position,A.Position)+B.Position+C.Position;
        if(Box.Max.Z<=PreserveZ || Box.ComputeSquaredDistanceToPoint(Cut.Centre)>ReachSq ||
            FVector::DistSquared(Cut.Centre,FMath::ClosestPointOnTriangleToPoint(Cut.Centre,A.Position,B.Position,C.Position))>ReachSq)
        {
            for(int J=0;J<3;++J)
            {
                const auto Old=Ind[I+J];
                auto& Mapped=Remap[Old];
                if(Mapped==INDEX_NONE)
                {
                    Mapped=Out.ProcVertexBuffer.Add(V[Old]);
                    Out.SectionLocalBox+=V[Old].Position;
                }
                Out.ProcIndexBuffer.Add(Mapped);
            }
            continue;
        }
        FBreachPolygon Inside={A,B,C};
        for(const FVector& N:Cut.Planes)
        {
            if(Inside.Num()<3)break;
            FBreachPolygon Keep,Discard;
            Split(Inside,N,1.+N.Dot(Cut.Centre),Discard,Keep);
            for(int J=2;J<Keep.Num();++J)Triangle(Out,Keep[0],Keep[J-1],Keep[J]);
            Inside=MoveTemp(Discard);
        }
        // Close the cut edge with a dark broken reveal. Only edges on the
        // subtractor belong to the breach, never the source triangle's seams.
        if(Inside.Num()<3)continue;
        Emit(Detached,Inside);
        for(int J=0;J<Inside.Num();++J)
        {
            const FVector P=Inside[J].Position,Q=Inside[(J+1)%Inside.Num()].Position;
            if(FVector::DistSquared(P,Q)<.25)continue;
            for(const auto& N:Cut.Planes)
                if(FMath::Abs(Cut.Signed(P,N))<1.e-5 && FMath::Abs(Cut.Signed(Q,N))<1.e-5)
                {
                    const FVector Depth=A.Normal*15.;
                    Face(OutsideReveal,P,Q,Q-Depth,P-Depth,FColor(177,157,145),-N);
                    Face(InsideReveal,Q,P,P-Depth,Q-Depth,FColor(171,151,137),N);
                    break;
                }
        }
    }
    S=MoveTemp(Out);
}

static UProceduralMeshComponent* Publish(AActor* Owner,FSections& Sections,
    TFunctionRef<UMaterialInterface*(int32)> Material,bool Solid,FName Tag,
    bool StartLive=true,FVector Pivot=FVector::ZeroVector,const TArray<FVector>* Convex=nullptr)
{
    if(Sections.IsEmpty())return nullptr;
    auto* Component=NewObject<UProceduralMeshComponent>(Owner,NAME_None,RF_Transient);
    Component->SetMobility(EComponentMobility::Movable);
    Component->SetCanEverAffectNavigation(false);
    Component->SetGenerateOverlapEvents(false);
    Component->SetVisibleInRayTracing(false);
    Component->bUseAsyncCooking=false;
    Component->bUseComplexAsSimpleCollision=Convex==nullptr;
    Component->SetCollisionProfileName(Solid?TEXT("BlockAll"):TEXT("NoCollision"));
    Component->SetCollisionEnabled(Solid&&StartLive?ECollisionEnabled::QueryAndPhysics:ECollisionEnabled::NoCollision);
    Component->SetWorldLocation(Pivot);
    Component->ComponentTags.Add(Tag);
    // Batch all sections before a single synchronous Chaos cook.
    Component->SetProcMeshSection(Sections.Num()-1,FSection());
    int32 Index=0;
    for(auto& Pair:Sections)
    {
        if(!Pivot.IsNearlyZero())
        {
            for(auto& Vertex:Pair.Value.ProcVertexBuffer)Vertex.Position-=Pivot;
            if(Pair.Value.SectionLocalBox.IsValid)Pair.Value.SectionLocalBox=Pair.Value.SectionLocalBox.ShiftBy(-Pivot);
        }
        Pair.Value.bEnableCollision=Solid;
        Component->SetMaterial(Index,Material(Pair.Key));
        if(Index==Sections.Num()-1)Component->SetProcMeshSection(Index,Pair.Value);
        else *Component->GetProcMeshSection(Index)=MoveTemp(Pair.Value);
        ++Index;
    }
    if(Convex)
    {
        // Debris contacts the map and other fragments. It never blocks the
        // AI visibility channel or applies an impulse to a soldier.
        Component->SetCollisionObjectType(ECC_PhysicsBody);
        Component->SetCollisionResponseToAllChannels(ECR_Ignore);
        Component->SetCollisionResponseToChannel(ECC_WorldStatic,ECR_Block);
        Component->SetCollisionResponseToChannel(ECC_WorldDynamic,ECR_Block);
        Component->SetCollisionResponseToChannel(ECC_PhysicsBody,ECR_Block);
        Component->AddCollisionConvexMesh(*Convex);
        Component->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
    }
    Component->RegisterComponent();
    return Component;
}

static FSections Read(const FCombatGroundSource& Source,const FTransform& Pose)
{
    FSections Sections;
    for(const auto& Cell:Source.Cells)
    {
        FSection Raw;
        if(!UCombatGroundData::Decode(Cell,Raw))return {};
        FSection& S=Sections.FindOrAdd(Cell.Material);
        const int32 Base=S.ProcVertexBuffer.Num();
        for(auto& V:Raw.ProcVertexBuffer)
        {
            V.Position=Pose.TransformPosition(V.Position);
            V.Normal=Pose.TransformVectorNoScale(V.Normal);
            V.Tangent.TangentX=Pose.TransformVectorNoScale(V.Tangent.TangentX);
            S.SectionLocalBox+=V.Position;
            S.ProcVertexBuffer.Add(V);
        }
        for(auto Id:Raw.ProcIndexBuffer)S.ProcIndexBuffer.Add(Id+Base);
    }
    return Sections;
}
