// Brick courses in centimetres, centred on the first contact. A site is
// local to one wall face, not a health bar for a whole building/storey.
struct FWallSite
{
    FVector Origin,Normal,Right,Up;
    int Stage=0;
    TMap<FIntPoint,double> Removed;
    double Thickness=26.;
    static constexpr double Width=20.5,Height=8.5;
    FWallSite(FVector Position,FVector Outward):Origin(Position),Normal(Outward)
    {
        Right=FVector::UpVector.Cross(Normal).GetSafeNormal();
        if(Right.IsNearlyZero())Right=FVector::RightVector;
        Up=Normal.Cross(Right).GetSafeNormal();
    }
    double Shift(int Row) const {return (Row&1)?.5:0.;}
    FVector Centre(int Col,int Row) const
    {
        return Origin+Right*((Col+Shift(Row))*Width)+Up*(Row*Height);
    }
};

struct FBrickPiece
{
    FSections Faces;
    FVector Outward;
    double Depth=0;
    bool HasSurface() const
    {
        for(const auto& Pair:Faces)if(Pair.Value.ProcIndexBuffer.Num())return true;
        return false;
    }
};

static void SplitAt(FBreachPolygon& Work,FVector N,double D,FSection& Retained)
{
    FBreachPolygon Outside,Inside;
    Split(Work,N,D,Inside,Outside);
    Emit(Retained,Outside);
    Work=MoveTemp(Inside);
}

// Keep the exact source polygon on the piece. Only its broken edges and the
// newly exposed core are new geometry. A recessed rear surface on the wall
// continues to block line traces until the third strike.
static void Flake(FBrickPiece& Piece,int Slot,const FBreachPolygon& Poly,FSection& Core,
    bool Through,double Recess)
{
    if(Poly.Num()<3)return;
    Piece.Faces.FindOrAdd(Slot);
    auto& Sides=Piece.Faces.FindOrAdd(-1);
    auto& Skin=Piece.Faces.FindChecked(Slot);
    const FVector N=Piece.Outward;
    auto Inner=[&](const FVertex& V)
    {
        FVertex P=V;
        P.Position-=N*Recess;
        P.Color=FColor(142,116,92);
        P.UV0=FVector2D(P.Position.Dot(P.Tangent.TangentX),P.Position.Dot(N.Cross(P.Tangent.TangentX)))/154.;
        return P;
    };
    for(int J=2;J<Poly.Num();++J)
    {
        const auto& A=Poly[0];const auto& B=Poly[J-1];const auto& C=Poly[J];
        if((B.Position-A.Position).Cross(C.Position-A.Position).SizeSquared()<.0001)continue;
        Triangle(Skin,A,B,C);
        FVertex X=Inner(A),Y=Inner(B),Z=Inner(C);
        if(!Through)Triangle(Core,X,Y,Z);
        X.Normal=Y.Normal=Z.Normal=-N;
        Triangle(Sides,X,Z,Y);
    }
    for(int J=0;J<Poly.Num();++J)
    {
        const auto& V=Poly[J];
        const auto& W=Poly[(J+1)%Poly.Num()];
        const FVector Edge=W.Position-V.Position;
        if(Edge.SizeSquared()<.01)continue;
        const FVector Out=Edge.Cross(N).GetSafeNormal();
        const FVector A=V.Position,B=W.Position,C=Inner(W).Position,D=Inner(V).Position;
        Face(Sides,A,B,C,D,FColor(163,134,112),Out);

    }
}

// Partition only the neighbourhood of the contact. No centroid selection:
// a single 10 m source triangle must never leave the wall as one fragment.
static TArray<FBrickPiece> ExtractBricks(FSections& Model,FWallSite& Site,FRandomStream& Random,
    double Floor,int& RemovedCells)
{
    const bool Through=Site.Stage>=3;
    const double W=Site.Width,H=Site.Height;
    const int Budget=Site.Stage==1?Random.RandRange(3,5):Site.Stage==2?Random.RandRange(7,9):Random.RandRange(20,25);
    struct FCandidate { FIntPoint Id; double Score; };
    TArray<FCandidate> Candidates;
    const int Limit=Through?6:4;
    for(int Row=-Limit;Row<=Limit;++Row)for(int Col=-3;Col<=3;++Col)
    {
        const FIntPoint Cell(Col,Row);
        if(!Through && Site.Removed.Contains(Cell))continue;
        const double X=(Col+Site.Shift(Row))*W,Y=Row*H;
        const double Score=(X*X+Y*Y*1.32)*Random.FRandRange(.74,1.31);
        Candidates.Add({Cell,Score});
    }
    Candidates.Sort([](const FCandidate& A,const FCandidate& B){return A.Score<B.Score;});
    // Select only cells intersecting an actual surface, so a door or window
    // next to the impact does not consume the first 3-5 pieces.
    TSet<FIntPoint> Available;
    const FVector N=Site.Normal,Right=Site.Right,Up=Site.Up;
    const double Z0=Site.Origin.Dot(N),Y0=Site.Origin.Dot(Up),X0=Site.Origin.Dot(Right);
    const double Back=Through?FMath::Max(33.,Site.Thickness+2.):Site.Stage==1?4.:6.;
    const double Front=Through?13.:4.;
    const double Range=Through?107.:95.;
    for(const auto& Pair:Model)
    {
        const auto& S=Pair.Value;
        if(S.SectionLocalBox.ComputeSquaredDistanceToPoint(Site.Origin)>Range*Range)continue;
        const auto& V=S.ProcVertexBuffer;
        const auto& Ind=S.ProcIndexBuffer;
        for(int I=0;I<Ind.Num();I+=3)
        {
            const auto& A=V[Ind[I]];const auto& B=V[Ind[I+1]];const auto& C=V[Ind[I+2]];
            if(Site.Stage==1 && A.Normal.Dot(N)<-.87)
            {
                const auto D=Site.Origin-FMath::ClosestPointOnTriangleToPoint(Site.Origin,A.Position,B.Position,C.Position);
                const double T=D.Dot(N);
                if(T>7. && T<39. && (D-T*N).SizeSquared()<1.)Site.Thickness=T;
            }
            if(FMath::Max3(A.Position.Z,B.Position.Z,C.Position.Z)<=Floor ||
                FMath::Abs(A.Normal.Dot(N))<.65)continue;
            const FBox Box=FBox(A.Position,A.Position)+B.Position+C.Position;
            if(Box.ComputeSquaredDistanceToPoint(Site.Origin)>Range*Range)continue;
            for(const auto& Test:Candidates)
            {
                if(Available.Contains(Test.Id))continue;
                const FVector Centre=Site.Centre(Test.Id.X,Test.Id.Y);
                const FVector P=FMath::ClosestPointOnTriangleToPoint(Centre,A.Position,B.Position,C.Position);
                const FVector D=P-Centre;
                if(D.Dot(N)>Front+.01 || D.Dot(N)<-Back-.01 ||
                    FMath::Abs(D.Dot(Up))>H*.36 || FMath::Abs(D.Dot(Right))>W*.37)continue;
                Available.Add(Test.Id);
            }
        }
    }
    TSet<FIntPoint> Selected;
    int Low=Limit,High=-Limit;
    for(const auto& Test:Candidates)
    {
        if(!Available.Contains(Test.Id))continue;
        Selected.Add(Test.Id);
        Low=FMath::Min(Low,Test.Id.Y);High=FMath::Max(High,Test.Id.Y);
        if(Selected.Num()>=Budget)break;
    }
    RemovedCells=Selected.Num();
    if(!RemovedCells)return {};
    TArray<FBrickPiece> Pieces;
    TMap<FIntVector,int> Groups;
    TMap<FIntPoint,double> Depths;
    for(const auto& Id:Selected)
        Depths.Add(Id,Through?Site.Thickness:Site.Stage==1?Random.FRandRange(3.7,5.3):Random.FRandRange(5.7,7.9));
    FSection Core;
    for(auto& Pair:Model)
    {
        auto& S=Pair.Value;
        if(S.SectionLocalBox.ComputeSquaredDistanceToPoint(Site.Origin)>Range*Range)continue;
        FSection Keep;
        const auto& Ind=S.ProcIndexBuffer;
        const auto& V=S.ProcVertexBuffer;
        TArray<int32> Map;
        Map.Init(INDEX_NONE,V.Num());
        for(int I=0;I<Ind.Num();I+=3)
        {
            const auto& A=V[Ind[I]];const auto& B=V[Ind[I+1]];const auto& C=V[Ind[I+2]];
            const FBox Box=FBox(A.Position,A.Position)+B.Position+C.Position;
            if(Box.Max.Z<=Floor || Box.ComputeSquaredDistanceToPoint(Site.Origin)>Range*Range ||
               (!Through && FMath::Abs(A.Normal.Dot(N))<.65) ||
               FVector::DistSquared(Site.Origin,FMath::ClosestPointOnTriangleToPoint(Site.Origin,A.Position,B.Position,C.Position))>Range*Range)
            {
                for(int J=0;J<3;++J)
                {
                    const auto K=Ind[I+J];
                    if(Map[K]<0){Map[K]=Keep.ProcVertexBuffer.Add(V[K]);Keep.SectionLocalBox+=V[K].Position;}
                    Keep.ProcIndexBuffer.Add(Map[K]);
                }
                continue;
            }
            FBreachPolygon Work={A,B,C};
            SplitAt(Work,N,Z0+Front,Keep);
            SplitAt(Work,-N,Back-Z0,Keep);
            SplitAt(Work,-Up,-Y0-(Low-.5)*H,Keep);
            SplitAt(Work,Up,Y0+(High+.5)*H,Keep);
            for(int Row=Low;Row<=High && Work.Num()>=3;++Row)
            {
                FBreachPolygon Strip,Next;
                Split(Work,Up,Y0+(Row+.5)*H,Strip,Next);
                Work=MoveTemp(Next);
                if(Strip.Num()<3)continue;
                SplitAt(Strip,-Right,-X0-(-3.5+Site.Shift(Row))*W,Keep);
                for(int Col=-3;Col<=3 && Strip.Num()>=3;++Col)
                {
                    FBreachPolygon Cell,Rest;
                    Split(Strip,Right,X0+(Col+.5+Site.Shift(Row))*W,Cell,Rest);
                    Strip=MoveTemp(Rest);
                    if(Cell.Num()<3)continue;
                    if(!Selected.Contains(FIntPoint(Col,Row))){Emit(Keep,Cell);continue;}
                    const int Layers=Through?5:1;
                    for(int L=0;L<Layers && Cell.Num()>=3;++L)
                    {
                        FBreachPolygon Piece,Deeper;
                        if(L==Layers-1)Piece=MoveTemp(Cell);
                        else Split(Cell,-N,12.*(L+1)-Front-Z0,Piece,Deeper);
                        Cell=MoveTemp(Deeper);
                        if(Piece.Num()<3)continue;
                        const FIntVector Key(Col,Row,L);
                        int* Found=Groups.Find(Key);
                        if(!Found)
                        {
                            const int K=Pieces.AddDefaulted();
                            Found=&Groups.Add(Key,K);
                            auto& Frag=Pieces[K];
                            Frag.Outward=L>=2?-N:N;
                            Frag.Depth=Through?Random.FRandRange(3.1,5.2):Depths.FindChecked(FIntPoint(Col,Row));
                        }
                        auto& Frag=Pieces[*Found];
                        if(Through && (Pair.Key<0 || FMath::Abs(A.Normal.Dot(N))<.65))
                            Emit(Frag.Faces.FindOrAdd(Pair.Key),Piece);
                        else Flake(Frag,Pair.Key,Piece,Core,Through,Frag.Depth);
                    }
                }
                Emit(Keep,Strip);
            }
            Emit(Keep,Work);
        }
        S=MoveTemp(Keep);
    }
    // Edge returns belong only on the perimeter. A polygon fan has
    // internal diagonals, and adjacent staggered rows share half a brick.
    // Extruding those edges would leave a visible lattice across a breach.
    for(const auto& Id:Selected)
    {
        const FVector C=Site.Centre(Id.X,Id.Y);
        const double Deep=Depths.FindChecked(Id);
        auto Rim=[&](FVector A,FVector B,FVector Direction)
        {
            const auto Sample=(A+B)*.5+Direction*.2-Site.Origin;
            const int Row=FMath::RoundToInt(Sample.Dot(Up)/H);
            const int Col=FMath::RoundToInt(Sample.Dot(Right)/W-Site.Shift(Row));
            const FIntPoint Next(Col,Row);
            const double Adjacent=Selected.Contains(Next)?Depths.FindChecked(Next):Site.Removed.FindRef(Next);
            if(Adjacent>=Deep-.02)return;
            Face(Core,A-N*Adjacent,B-N*Adjacent,B-N*Deep,A-N*Deep,FColor(162,139,113),-Direction);
        };
        for(double Sign:{-1.,1.})
        {
            const auto Side=C+Right*(Sign*W*.5);
            Rim(Side-Up*H*.5,Side+Up*H*.5,Right*Sign);
            const auto End=C+Up*(Sign*H*.5);
            Rim(End-Right*W*.5,End,Up*Sign);
            Rim(End,End+Right*W*.5,Up*Sign);
        }
    }
    if(Core.ProcIndexBuffer.Num())
    {
        auto& Reveal=Model.FindOrAdd(-1);
        const int Base=Reveal.ProcVertexBuffer.Num();
        Reveal.SectionLocalBox+=Core.SectionLocalBox;
        Reveal.ProcVertexBuffer.Append(MoveTemp(Core.ProcVertexBuffer));
        for(int Id:Core.ProcIndexBuffer)Reveal.ProcIndexBuffer.Add(Base+Id);
    }
    for(const auto& Id:Selected)Site.Removed.Add(Id,Through?Site.Thickness:Depths.FindRef(Id));
    Pieces.RemoveAll([](const auto& Piece){return !Piece.HasSurface();});
    return Pieces;
}
