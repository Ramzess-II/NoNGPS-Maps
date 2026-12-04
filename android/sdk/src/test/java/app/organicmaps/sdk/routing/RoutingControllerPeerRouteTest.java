package app.organicmaps.sdk.routing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.mockStatic;

import app.organicmaps.sdk.Router;
import app.organicmaps.sdk.location.PeerRouteState;
import app.organicmaps.sdk.util.log.Logger;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;
import org.junit.Test;
import org.mockito.MockedStatic;

public class RoutingControllerPeerRouteTest
{
  private final List<Runnable> mQueue = new ArrayList<>();
  private final List<PeerRouteState> mSent = new ArrayList<>();

  private static final class Controller extends RoutingController
  {
    RouteMarkData[] marks = new RouteMarkData[0];

    @Override
    RouteMarkData[] getRoutePoints()
    {
      return marks;
    }
  }

  private Controller newController()
  {
    final Controller controller = new Controller();
    controller.setPeerRouteHooks(mQueue::add, mSent::add);
    return controller;
  }

  private static RouteMarkData mark(RouteMarkType type, boolean myPosition, String title, double lat, double lon)
  {
    return new RouteMarkData(title, "", type, 0, true, myPosition, false, lat, lon);
  }

  @SuppressWarnings({"rawtypes", "unchecked"})
  private static void setState(RoutingController controller, String name) throws ReflectiveOperationException
  {
    final Class stateClass = Class.forName(RoutingController.class.getName() + "$State");
    final Method setState = RoutingController.class.getDeclaredMethod("setState", stateClass);
    setState.setAccessible(true);
    try (MockedStatic<Logger> ignored = mockStatic(Logger.class))
    {
      setState.invoke(controller, Enum.valueOf(stateClass, name));
    }
  }

  private static void call(RoutingController controller, String name) throws ReflectiveOperationException
  {
    final Method method = RoutingController.class.getDeclaredMethod(name);
    method.setAccessible(true);
    method.invoke(controller);
  }

  private static void setFlag(RoutingController controller, boolean value) throws ReflectiveOperationException
  {
    final Field field = RoutingController.class.getDeclaredField("mStartWhenBuilt");
    field.setAccessible(true);
    field.setBoolean(controller, value);
  }

  private static boolean getFlag(RoutingController controller) throws ReflectiveOperationException
  {
    final Field field = RoutingController.class.getDeclaredField("mStartWhenBuilt");
    field.setAccessible(true);
    return field.getBoolean(controller);
  }

  private static void fireRoutingEvent(RoutingController controller, int code) throws ReflectiveOperationException
  {
    final Field listener = RoutingController.class.getDeclaredField("mRoutingListener");
    listener.setAccessible(true);
    ((RoutingListener) listener.get(controller)).onRoutingEvent(code, new String[0]);
  }

  @Test
  public void startAtTheCarIsNotSentAsAPoint() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    controller.marks = new RouteMarkData[] {mark(RouteMarkType.Start, true, "My position", 1, 2),
                                            mark(RouteMarkType.Intermediate, false, "Stop", 3, 4),
                                            mark(RouteMarkType.Finish, false, "Home", 5, 6)};
    setState(controller, "PREPARE");
    final PeerRouteState planned = controller.getPeerRouteState();
    assertEquals(PeerRouteState.Mode.PLANNED, planned.mMode);
    assertFalse(planned.mStartPoint);
    assertEquals(2, planned.mPoints.size());
    assertEquals("Stop", planned.mPoints.get(0).mName);
    assertEquals(5, planned.mPoints.get(1).mLat, 0);
  }

  @Test
  public void anotherStartIsTheFirstPointAndNavigationIsTold() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    controller.marks = new RouteMarkData[] {mark(RouteMarkType.Start, false, "Work", 1, 2),
                                            mark(RouteMarkType.Finish, false, null, 5, 6)};
    setState(controller, "NAVIGATION");
    final PeerRouteState navigating = controller.getPeerRouteState();
    assertEquals(PeerRouteState.Mode.NAVIGATING, navigating.mMode);
    assertTrue(navigating.mStartPoint);
    assertEquals("", navigating.mPoints.get(1).mName);
  }

  @Test
  public void aLoneStartIsNotShared() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    controller.marks = new RouteMarkData[] {mark(RouteMarkType.Start, false, "Work", 1, 2)};
    setState(controller, "PREPARE");
    assertNull(controller.getPeerRouteState());
  }

  @Test
  public void noRouteIsAnEndedState() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    setState(controller, "PREPARE");
    final PeerRouteState ended = controller.getPeerRouteState();
    assertEquals(PeerRouteState.Mode.ENDED, ended.mMode);
    assertTrue(ended.mPoints.isEmpty());
    assertEquals(Router.Vehicle.getType(), ended.mRouter);
  }

  @Test
  public void aStateWithoutRoutePointsIsEndedWhateverTheControllerThinks() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    controller.marks = new RouteMarkData[] {mark(RouteMarkType.Finish, false, "Home", 5, 6)};
    setState(controller, "NONE");
    assertEquals(PeerRouteState.Mode.ENDED, controller.getPeerRouteState().mMode);
  }

  @Test
  public void severalChangesOfOneActionAreToldOnce() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    controller.marks = new RouteMarkData[] {mark(RouteMarkType.Finish, false, "Home", 5, 6)};
    setState(controller, "PREPARE");
    call(controller, "markChanged");
    call(controller, "markChanged");
    assertEquals(1, mQueue.size());
    assertTrue(mSent.isEmpty());

    mQueue.get(0).run();
    assertEquals(1, mSent.size());
    assertEquals(PeerRouteState.Mode.PLANNED, mSent.get(0).mMode);
    // The next action is told again.
    call(controller, "markChanged");
    assertEquals(2, mQueue.size());
  }

  @Test
  public void whatTheOtherPhoneOrARebuildChangesIsNotTold() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    final Method quietly = RoutingController.class.getDeclaredMethod("quietly", Runnable.class);
    quietly.setAccessible(true);
    quietly.invoke(controller, (Runnable) () -> {
      try
      {
        call(controller, "markChanged");
      }
      catch (ReflectiveOperationException e)
      {
        throw new AssertionError(e);
      }
    });
    assertTrue(mQueue.isEmpty());
  }

  @Test
  public void theRouteOfTheOtherPhoneDropsAChangeThatWaitsToBeTold() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    call(controller, "markChanged");
    assertEquals(1, mQueue.size());
    // applyPeerRoute() clears what waits before it changes anything, see shareRoute().
    final Field queued = RoutingController.class.getDeclaredField("mShareQueued");
    queued.setAccessible(true);
    queued.setBoolean(controller, false);
    mQueue.get(0).run();
    assertTrue(mSent.isEmpty());
  }

  @Test
  public void aChangeOfTheUserCancelsTheStartTheOtherPhoneAskedFor() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    setFlag(controller, true);
    call(controller, "markChanged");
    assertFalse(getFlag(controller));
  }

  @Test
  public void aChangeOfTheUserDropsTheStartWithoutAContainer() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    final Field field = RoutingController.class.getDeclaredField("mStartWithoutContainer");
    field.setAccessible(true);
    field.setBoolean(controller, true);
    call(controller, "markChanged");
    assertFalse(field.getBoolean(controller));
  }

  @Test
  public void theCarShowingTheMapStartsWithoutAContainer()
  {
    final Controller controller = newController();
    assertFalse(controller.startsWithoutContainer(false));
    assertTrue(controller.startsWithoutContainer(true));
    controller.setCarConnected(true);
    assertTrue(controller.startsWithoutContainer(false));
    controller.attach(mock(RoutingController.Container.class));
    assertFalse(controller.startsWithoutContainer(true));
  }

  @Test
  public void aChangeOfTheUserMakesTheRouteTheirOwn() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    final Field field = RoutingController.class.getDeclaredField("mRouteFromPeer");
    field.setAccessible(true);
    field.setBoolean(controller, true);
    call(controller, "markChanged");
    assertFalse(field.getBoolean(controller));
  }

  @Test
  public void closingAFailedReceivedRouteIsNotTold() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    setState(controller, "PREPARE");
    final Field peer = RoutingController.class.getDeclaredField("mRouteFromPeer");
    peer.setAccessible(true);
    peer.setBoolean(controller, true);
    final Field build = RoutingController.class.getDeclaredField("mBuildState");
    build.setAccessible(true);
    @SuppressWarnings({"rawtypes", "unchecked"})
    final Object error = Enum.valueOf((Class) build.getType(), "ERROR");
    build.set(controller, error);
    controller.markCancelled();
    assertTrue(mQueue.isEmpty());
    assertTrue(peer.getBoolean(controller));

    peer.setBoolean(controller, false);
    controller.markCancelled();
    assertEquals(1, mQueue.size());
  }

  @Test
  public void closingNothingIsNotTold()
  {
    final Controller controller = newController();
    controller.markCancelled();
    assertTrue(mQueue.isEmpty());
  }

  @Test
  public void aContainerWithoutAPlanScreenRunsTheCompletionAtOnce()
  {
    final boolean[] ran = {false};
    new RoutingController.Container() {}.showRoutePlan(true, () -> ran[0] = true);
    assertTrue(ran[0]);
  }

  @Test
  public void anEndedEarlierBuildKeepsTheAskedStartAndAFailureDropsIt() throws ReflectiveOperationException
  {
    final Controller controller = newController();
    controller.attach(mock(RoutingController.Container.class));
    try (MockedStatic<Logger> ignored = mockStatic(Logger.class);
         MockedStatic<RoutingOptions> options = mockStatic(RoutingOptions.class))
    {
      setFlag(controller, true);
      fireRoutingEvent(controller, ResultCodes.CANCELLED);
      assertTrue(getFlag(controller));

      fireRoutingEvent(controller, ResultCodes.ROUTE_NOT_FOUND);
      assertFalse(getFlag(controller));
    }
  }
}
