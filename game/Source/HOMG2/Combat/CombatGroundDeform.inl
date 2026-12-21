// Local subdivision keeps the undisturbed terrain at its authored resolution.
// Each cell is rebuilt from its original data plus all overlapping stamps, so
// repeated hits cannot accumulate tessellation or double-apply displacement.
namespace
{
struct FGroundSample
{
    double Height=0, Distance=2.;
    FVector Slope=FVector::ZeroVector;
    bool Paved=false;
};

struct FCellBuilder
{
    TArray<const FCombatCrater*,TInlineAllocator<8>> Stamps;
    TMap<uint64,uint32> HalfEdges;
    FProcMeshSection Base,Bed;
    TArray<FGroundSample> Samples;
    TArray<int32> BedIds;
    bool Dressing=false;
    bool PhysicsOnly=false;
    bool Narrow=false;
    // Midpoints follow the source texture. Offset whole repeats per cell
    // before writing half-precision UVs, especially on kilometre-long roads.
    FVector2D UVOrigin=FVector2D::ZeroVector;
    void LocalizeUV()
    {
        if(Base.ProcVertexBuffer.IsEmpty())return;
        const auto Anchor=Base.ProcVertexBuffer[0].UV0;
        UVOrigin=FVector2D(FMath::FloorToDouble(Anchor.X),FMath::FloorToDouble(Anchor.Y));
        for(auto& V:Base.ProcVertexBuffer)V.UV0-=UVOrigin;
    }

    FGroundSample Evaluate(FVector P) const
    {
        FGroundSample Result;
        for(const FCombatCrater* C:Stamps)
        {
            if(!C->Disturbs(P))continue;
            const double D=C->Distance(P);
            if(D>=1.65)continue;
            const double H=C->Height(D,P);
            // Cut through old lips, never fill an existing cavity with a new lip.
            if(H<0.)Result.Height=FMath::Min(Result.Height,H);
            else if(Result.Height>=0.)Result.Height=FMath::Max(Result.Height,H);
            if(D<Result.Distance)
            {
                Result.Distance=D;
                Result.Paved=C->Surface==EImpactGround::Pavement;
            }
        }
        return Result;
    }

    uint32 Midpoint(uint32 A,uint32 B)
    {
        const uint64 Key=(uint64(FMath::Min(A,B))<<32)|uint64(FMath::Max(A,B));
        if(const uint32* Found=HalfEdges.Find(Key))return *Found;
        const auto& U=Base.ProcVertexBuffer[A];
        const auto& V=Base.ProcVertexBuffer[B];
        FProcMeshVertex M;
        M.Position=(U.Position+V.Position)*.5;
        M.Normal=(U.Normal+V.Normal).GetSafeNormal();
        M.Tangent=FProcMeshTangent((U.Tangent.TangentX+V.Tangent.TangentX).GetSafeNormal(),U.Tangent.bFlipTangentY);
        M.Color=FColor((int(U.Color.R)+V.Color.R)/2,(int(U.Color.G)+V.Color.G)/2,
            (int(U.Color.B)+V.Color.B)/2,(int(U.Color.A)+V.Color.A)/2);
        M.UV0=(U.UV0+V.UV0)*.5;
        M.UV1=(U.UV1+V.UV1)*.5;
        const uint32 Index=Base.ProcVertexBuffer.Add(M);
        HalfEdges.Add(Key,Index);
        return Index;
    }

    void Refine(uint32 A,uint32 B,uint32 C,int32 Level=0)
    {
        const auto& V=Base.ProcVertexBuffer;
        const FVector X=V[A].Position,Y=V[B].Position,Z=V[C].Position;
        const double AB=FVector::DistSquared2D(X,Y),BC=FVector::DistSquared2D(Y,Z),CA=FVector::DistSquared2D(Z,X);
        const double Longest=FMath::Max3(AB,BC,CA);
        const FVector Low=X.ComponentMin(Y).ComponentMin(Z);
        const FVector High=X.ComponentMax(Y).ComponentMax(Z);
        for(const auto* S:Stamps)
        {
            const double DX=FMath::Max3(Low.X-S->Centre.X,S->Centre.X-High.X,0.);
            const double DY=FMath::Max3(Low.Y-S->Centre.Y,S->Centre.Y-High.Y,0.);
            const double Spacing=PhysicsOnly?FMath::Clamp(S->Radius/(Narrow?2.7:4.2),12.,47.):
                (Dressing || Narrow)?FMath::Clamp(S->Radius/5.,14.,42.):FMath::Clamp(S->Radius/10.5,6.,19.);
            if(Level>=28 || Longest<=Spacing*Spacing || DX*DX+DY*DY>FMath::Square(S->Radius*1.94))continue;
            if(BC>AB && BC>=CA){const uint32 Old=A;A=B;B=C;C=Old;}
            else if(CA>AB){const uint32 Old=C;C=B;B=A;A=Old;}
            const uint32 Mid=Midpoint(A,B);
            Refine(A,Mid,C,Level+1);
            Refine(Mid,B,C,Level+1);
            return;
        }
        Base.ProcIndexBuffer.Append({A,B,C});
    }

    int32 BedVertex(uint32 I)
    {
        if(BedIds[I]!=INDEX_NONE)return BedIds[I];
        auto V=Base.ProcVertexBuffer[I];
        V.UV0=(FVector2D(V.Position)-FVector2D(Stamps[0]->Centre))*.01;
        V.UV1=FVector2D(Samples[I].Distance,Samples[I].Paved?1.:0.);
        V.Color=FColor::White;
        V.Tangent=FProcMeshTangent(FVector::VectorPlaneProject(FVector::ForwardVector,V.Normal).GetSafeNormal(),false);
        Bed.SectionLocalBox+=V.Position;
        return BedIds[I]=Bed.ProcVertexBuffer.Add(V);
    }

    void Carve()
    {
        const auto Original=MoveTemp(Base.ProcIndexBuffer);
        for(int32 I=0;I<Original.Num();I+=3)Refine(Original[I],Original[I+1],Original[I+2]);
        auto& Vertices=Base.ProcVertexBuffer;
        if(!PhysicsOnly)
        {
            Samples.SetNum(Vertices.Num());
            BedIds.Init(INDEX_NONE,Vertices.Num());
        }
        Base.SectionLocalBox.Init();
        for(int32 I=0;I<Vertices.Num();++I)
        {
            auto& V=Vertices[I];
            const FVector P=V.Position;
            const auto S=Evaluate(P);
            if(PhysicsOnly)
            {
                V.Position.Z+=S.Height;
                Base.SectionLocalBox+=V.Position;
                continue;
            }
            Samples[I]=S;
            if(S.Distance<1.65)
            {
                V.Position.Z+=S.Height;
                const float Shade=FMath::Lerp(.13f,1.f,float(FMath::SmoothStep(1.04,1.61,S.Distance)));
                V.Color=FColor(uint8(V.Color.R*Shade),uint8(V.Color.G*Shade),uint8(V.Color.B*Shade),V.Color.A);
                if(Dressing)V.Position.Z-=68.*(1.-FMath::SmoothStep(1.05,1.45,S.Distance));
            }
            Base.SectionLocalBox+=V.Position;
        }
        if(PhysicsOnly)return;
        const auto Faces=MoveTemp(Base.ProcIndexBuffer);
        // Compute the area-weighted gradient on the triangles we actually
        // display. The expensive noise/outline evaluation now runs once per
        // vertex, even when overlapping hits share the same patch.
        for(int32 I=0;I<Faces.Num();I+=3)
        {
            const uint32 A=Faces[I],B=Faces[I+1],C=Faces[I+2];
            if(Samples[A].Distance>=1.65 && Samples[B].Distance>=1.65 && Samples[C].Distance>=1.65)continue;
            FVector AB=Vertices[B].Position-Vertices[A].Position,AC=Vertices[C].Position-Vertices[A].Position;
            AB.Z=Samples[B].Height-Samples[A].Height;
            AC.Z=Samples[C].Height-Samples[A].Height;
            FVector Gradient=AB.Cross(AC);
            if(FMath::Abs(Gradient.Z)<1.e-5)continue;
            if(Gradient.Z<0.)Gradient*=-1.;
            Samples[A].Slope+=Gradient;
            Samples[B].Slope+=Gradient;
            Samples[C].Slope+=Gradient;
        }
        for(int32 I=0;I<Vertices.Num();++I)
        {
            const auto& S=Samples[I];
            if(S.Distance>=1.65 || S.Slope.Z<=1.e-5)continue;
            auto& V=Vertices[I];
            V.Normal=(V.Normal+FVector(S.Slope.X,S.Slope.Y,0.)*(V.Normal.Z/S.Slope.Z)).GetSafeNormal();
            V.Tangent.TangentX=FVector::VectorPlaneProject(V.Tangent.TangentX,V.Normal).GetSafeNormal();
        }
        Base.ProcIndexBuffer.Reserve(Faces.Num());
        for(int32 I=0;I<Faces.Num();I+=3)
        {
            const uint32 A=Faces[I],B=Faces[I+1],C=Faces[I+2];
            const double D=(Samples[A].Distance+Samples[B].Distance+Samples[C].Distance)/3.;
            if(D>=1.13)Base.ProcIndexBuffer.Append({A,B,C});
            else if(!Dressing)
            {
                for(uint32 Index:{A,B,C})Bed.ProcIndexBuffer.Add(BedVertex(Index));
            }
        }
    }
};

struct FGroundLayer
{
    const FCombatGroundSource* Source=nullptr;
    TWeakObjectPtr<UStaticMeshComponent> Original;
    TArray<TWeakObjectPtr<UProceduralMeshComponent>> Parts;
    TArray<FBox> Bounds;
    FTransform Transform;
    ECollisionEnabled::Type Collision=ECollisionEnabled::NoCollision;
    bool Visible=true;
    TSet<int32> Touched;
    bool Prepared=false;
    bool HasSurfaceNear(const FProcMeshSection& Mesh,const FCombatCrater& C) const
    {
        const FVector Local=Transform.InverseTransformPosition(C.Centre);
        const double R=C.Radius*1.98;
        const FVector A(Local.X-R,Local.Y-R,Local.Z-220.);
        const FVector B(Local.X+R,Local.Y+R,Local.Z+95.);
        const auto& V=Mesh.ProcVertexBuffer;
        const auto& Ind=Mesh.ProcIndexBuffer;
        for(int J=0;J<Ind.Num();J+=3)
        {
            const auto& X=V[Ind[J]].Position;
            const auto& Y=V[Ind[J+1]].Position;
            const auto& Z=V[Ind[J+2]].Position;
            const auto L=X.ComponentMin(Y).ComponentMin(Z);
            const auto H=X.ComponentMax(Y).ComponentMax(Z);
            if(H.X<A.X || L.X>B.X || H.Y<A.Y || L.Y>B.Y || H.Z<A.Z || L.Z>B.Z)continue;
            const FVector P=FMath::ClosestPointOnTriangleToPoint(Local,X,Y,Z);
            if(FVector::DistSquared2D(P,Local)<R*R)return true;
        }
        return false;
    }

    bool Intersects(int32 I,const FCombatCrater& C) const
    {
        const auto& Box=Bounds[I];
        const double DX=FMath::Max3(Box.Min.X-C.Centre.X,C.Centre.X-Box.Max.X,0.);
        const double DY=FMath::Max3(Box.Min.Y-C.Centre.Y,C.Centre.Y-Box.Max.Y,0.);
        return DX*DX+DY*DY<FMath::Square(C.Radius*2.15) && Box.Min.Z<C.Centre.Z+95. && Box.Max.Z>C.Centre.Z-220.;
    }

    bool MayNeedUpdate(const FCombatCrater& C) const
    {
        for(int32 I=0;I<Bounds.Num();++I)
        {
            if(!Intersects(I,C))continue;
            // Prepared layers unpack and test the cell only once in Refresh.
            // For a cold layer avoid materializing every cell on a bounds hit.
            if(!Parts.IsEmpty())return true;
            FProcMeshSection Mesh;
            if(Unpack(Source->Cells[I],Mesh) && HasSurfaceNear(Mesh,C))return true;
        }
        return false;
    }

    bool Contains(const UPrimitiveComponent* Component) const
    {
        if(Original.Get()==Component)return true;
        for(const auto& Weak:Parts)if(Weak.Get()==Component)return true;
        return false;
    }

    void Restore()
    {
        if(Parts.IsEmpty())return;
        for(auto& Part:Parts)if(Part.IsValid())Part->DestroyComponent();
        Parts.Reset();
        Touched.Reset();
        Prepared=false;
        if(Original.IsValid())
        {
            Original->SetVisibility(Visible);
            Original->SetCollisionEnabled(Collision);
        }
    }

    bool Refresh(const TArray<FCombatCrater>& Stamps,UMaterialInterface* BedMaterial,bool RestoreOnly=false)
    {
        auto* SM=Original.Get();
        if(!SM)return false;
        const bool Initial=Parts.IsEmpty();
        const auto Surface=EImpactGround(Source->Surface);
        if(Initial)Parts.SetNum(Source->Cells.Num());
        for(int32 I=0;I<Source->Cells.Num();++I)
        {
            if(!Initial && (RestoreOnly?!Touched.Contains(I):!Intersects(I,Stamps.Last())))continue;
            const double Start=FPlatformTime::Seconds();
            const auto& Cell=Source->Cells[I];
            FCellBuilder Build;
            if(!Unpack(Cell,Build.Base))return false;
            if(!Initial && !RestoreOnly && !HasSurfaceNear(Build.Base,Stamps.Last()))continue;
            if(!Stamps.IsEmpty())Touched.Add(I);
            Build.Dressing=Surface==EImpactGround::Dressing;
            for(const auto& C:Stamps)if(Intersects(I,C))Build.Stamps.Add(&C);
            for(auto& V:Build.Base.ProcVertexBuffer)
            {
                V.Position=Transform.TransformPosition(V.Position);
                V.Normal=Transform.TransformVectorNoScale(V.Normal);
                V.Tangent.TangentX=Transform.TransformVectorNoScale(V.Tangent.TangentX);
            }
            Build.Base.SectionLocalBox=Bounds[I];
            Build.LocalizeUV();
            FCellBuilder Physics;
            const bool Changed=!Build.Stamps.IsEmpty();
            if(Changed)
            {
                // Retain high-frequency breakup in the visible mesh while
                // collision follows the same bowl and rim at walking resolution.
                Build.Narrow=SM->GetStaticMesh()->GetFName()==FName(TEXT("SM_Curbs")) ||
                    SM->GetStaticMesh()->GetFName()==FName(TEXT("SM_Square"));
                if(Collision!=ECollisionEnabled::NoCollision)
                {
                    Physics.Base=Build.Base;
                    Physics.Stamps=Build.Stamps;
                    Physics.PhysicsOnly=true;
                    Physics.Narrow=Build.Narrow;
                    Physics.Carve();
                    Physics.Base.bSectionVisible=false;
                    Physics.Base.bEnableCollision=true;
                }
                Build.Carve();
            }
            const double GeometryDone=FPlatformTime::Seconds();
            auto* Part=Parts[I].Get();
            if(!Part)
            {
                // Use the source actor so map-specific floor and camera filters
                // continue to see the original actor tags after a hit.
                Part=NewObject<UProceduralMeshComponent>(SM->GetOwner(),NAME_None,RF_Transient);
                Part->SetMobility(EComponentMobility::Movable);
                Part->SetCanEverAffectNavigation(false);
                Part->SetGenerateOverlapEvents(false);
                Part->SetCastShadow(SM->CastShadow);
                Part->SetVisibleInRayTracing(false);
                Part->bUseAsyncCooking=false;
                Part->bUseComplexAsSimpleCollision=true;
                Part->SetCollisionProfileName(SM->GetCollisionProfileName());
                Part->SetCollisionEnabled(Collision);
                if(!Build.Dressing)Part->ComponentTags.Add(UCombatGroundComponent::SurfaceTag());
                if(SM->GetOwner()->ActorHasTag(TEXT("SF_Ground")) && Surface==EImpactGround::Pavement)
                    Part->ComponentTags.Add(UCombatGroundComponent::PavedTag());
                Part->SetMaterial(0,SM->GetMaterial(Cell.Material));
                Part->SetMaterial(1,BedMaterial);
                Parts[I]=Part;
            }
            // Submit the edited sections together, then update collision once.
            // SetProcMeshSection refreshes physics and bounds for all sections.
            if(Changed)
            {
                if(Part->GetNumSections()<2)
                {
                    if(auto* OldBase=Part->GetProcMeshSection(0))OldBase->bEnableCollision=false;
                    Part->SetProcMeshSection(1,FProcMeshSection());
                }
                *Part->GetProcMeshSection(0)=MoveTemp(Build.Base);
                *Part->GetProcMeshSection(1)=MoveTemp(Build.Bed);
                Part->SetProcMeshSection(2,Physics.Base);
            }
            else
            {
                if(auto* Old=Part->GetProcMeshSection(1))Old->Reset();
                if(auto* Old=Part->GetProcMeshSection(2))Old->Reset();
                Build.Base.bEnableCollision=Collision!=ECollisionEnabled::NoCollision;
                Part->SetProcMeshSection(0,Build.Base);
            }
            if(!Part->IsRegistered())Part->RegisterComponent();
            if(Changed && FParse::Param(FCommandLine::Get(),TEXT("GroundCost")))
                UE_LOG(LogTemp,Display,TEXT("GroundFX cost %s cell=%d gen=%.2f cook=%.2f verts=%d"),
                    *SM->GetStaticMesh()->GetName(),I,(GeometryDone-Start)*1000.,
                    (FPlatformTime::Seconds()-GeometryDone)*1000.,Part->GetProcMeshSection(0)->ProcVertexBuffer.Num());
        }
        if(RestoreOnly)Touched.Reset();
        if(Initial)
        {
            SM->SetVisibility(false);
            SM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
        return true;
    }
};
}
